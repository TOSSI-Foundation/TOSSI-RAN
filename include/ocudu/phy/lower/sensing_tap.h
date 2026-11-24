// SPDX-FileCopyrightText: 2026 TOSSI Foundation
// SPDX-License-Identifier: Apache-2.0

#pragma once

#include "ocudu/gateways/baseband/baseband_gateway_timestamp.h"
#include "ocudu/gateways/baseband/buffer/baseband_gateway_buffer_reader.h"
#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>

namespace ocudu {

/// \brief Sensing tap of the lower PHY: copies every transmitted and every received baseband buffer, with its radio
/// timestamp, into a ring for the gNB's monostatic sensing function.
///
/// The gNB's sensing section creates the tap (sensing_tap::create) before the lower PHY starts, with the ring in the
/// gNB's own memory (the sensing function runs inside the gNB) or in a shared memory file (it runs beside the gNB).
/// Without it, the environment variable OCUDU_SENSING_TAP names a shared memory file (ring size OCUDU_SENSING_TAP_MB,
/// default 256). Neither set, nothing changes. The writer never waits for the reader: a reader that falls more than
/// one ring behind loses records and resynchronises.
///
/// Layout: a 4096 byte header (tap_header) followed by the ring. Each record is a tap_record_header followed by
/// nof_channels x nof_samples complex int16 samples (I, Q), channel after channel, padded to 8 bytes. A record never
/// crosses the end of the ring: when it would not fit, the writer skips to the start, writing a type 0 (padding)
/// record header first if there is room for one. Positions are byte counts since the start (monotonic); the offset in
/// the ring is the position modulo ring_size. write_pos is published after the record is complete. srate_Hz is 0
/// until the lower PHY's first buffer. sfn0_timestamp (version 2) is the radio timestamp at which SFN 0, slot 0 starts
/// in the transmitted signal, valid once sfn0_known is 1: the sensing derives the SFN and slot of its measurements
/// from it (TS 38.483 9.2.1.17).
class sensing_tap
{
public:
  /// Record types.
  static constexpr uint32_t type_pad = 0;
  static constexpr uint32_t type_tx  = 1;
  static constexpr uint32_t type_rx  = 2;

  struct tap_header {
    char                  magic[8]; // "OCSTAP01"
    uint32_t              version;
    uint32_t              header_size;
    uint64_t              ring_size;
    std::atomic<double>   srate_Hz;
    std::atomic<uint64_t> write_pos;
    std::atomic<uint64_t> records;
    std::atomic<int64_t>  sfn0_timestamp;
    std::atomic<uint32_t> sfn0_known;
  };

  struct tap_record_header {
    uint32_t magic; // 0x53454e53 ("SNES" little endian)
    uint32_t type;
    uint64_t timestamp; // radio timestamp of the first sample, in samples
    uint32_t nof_samples;
    uint32_t nof_channels;
    uint64_t seq;
  };

  /// \brief Creates the process wide tap, before the lower PHY starts.
  ///
  /// \param ring_size_MB Ring size in MiB.
  /// \param file         Shared memory file of the ring; empty, the ring is in this process's memory.
  /// \return The tap, or nullptr when the memory cannot be had or a tap exists already.
  static sensing_tap* create(uint64_t ring_size_MB, const std::string& file);

  /// \brief Returns the process wide tap, or nullptr when sensing is off.
  ///
  /// The first call stores the sample rate in the header.
  static sensing_tap* get(double srate_Hz);

  /// Publishes the radio timestamp at which SFN 0, slot 0 starts in the transmitted signal.
  void set_sfn0_reference(int64_t radio_timestamp)
  {
    if (header->sfn0_known.load(std::memory_order_relaxed) == 0 ||
        header->sfn0_timestamp.load(std::memory_order_relaxed) != radio_timestamp) {
      header->sfn0_timestamp.store(radio_timestamp, std::memory_order_relaxed);
      header->sfn0_known.store(1, std::memory_order_release);
    }
  }

  /// Copies one baseband buffer into the ring.
  void write(uint32_t type, baseband_gateway_timestamp timestamp, const baseband_gateway_buffer_reader& buffer);

  /// Header and ring: the memory a reader in this process maps.
  void*    memory() const { return header; }
  uint64_t memory_size() const;

private:
  sensing_tap(tap_header* header, uint8_t* ring, uint64_t ring_size);

  tap_header*       header;
  uint8_t*          ring;
  uint64_t          ring_size;
  uint64_t          pos = 0;
  uint64_t          seq = 0;
  std::atomic<bool> srate_set{false};
  std::mutex        mutex;
};

} // namespace ocudu
