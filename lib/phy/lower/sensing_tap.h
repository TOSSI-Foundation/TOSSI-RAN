// SPDX-FileCopyrightText: 2026 TOSSI Foundation
// SPDX-License-Identifier: Apache-2.0

#pragma once

#include "ocudu/gateways/baseband/baseband_gateway_timestamp.h"
#include "ocudu/gateways/baseband/buffer/baseband_gateway_buffer_reader.h"
#include <atomic>
#include <cstdint>
#include <mutex>

namespace ocudu {

/// \brief Sensing tap of the lower PHY: copies every transmitted and every received baseband buffer, with its radio
/// timestamp, into a shared memory ring for a monostatic sensing agent running beside the gNB.
///
/// Enabled by the environment variable OCUDU_SENSING_TAP (the file, for example /dev/shm/ocudu-sensing-tap); the ring
/// size is OCUDU_SENSING_TAP_MB (default 256). Unset, nothing changes. The writer never waits for the reader: a reader
/// that falls more than one ring behind loses records and resynchronises.
///
/// Layout: a 4096 byte header (tap_header) followed by the ring. Each record is a tap_record_header followed by
/// nof_channels x nof_samples complex int16 samples (I, Q), channel after channel, padded to 8 bytes. A record never
/// crosses the end of the ring: when it would not fit, the writer skips to the start, writing a type 0 (padding)
/// record header first if there is room for one. Positions are byte counts since the start (monotonic); the offset in
/// the ring is the position modulo ring_size. write_pos is published after the record is complete.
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
    double                srate_Hz;
    std::atomic<uint64_t> write_pos;
    std::atomic<uint64_t> records;
  };

  struct tap_record_header {
    uint32_t magic; // 0x53454e53 ("SNES" little endian)
    uint32_t type;
    uint64_t timestamp; // radio timestamp of the first sample, in samples
    uint32_t nof_samples;
    uint32_t nof_channels;
    uint64_t seq;
  };

  /// Returns the process wide tap, or nullptr when OCUDU_SENSING_TAP is unset or the file cannot be mapped.
  static sensing_tap* get(double srate_Hz);

  /// Copies one baseband buffer into the ring.
  void write(uint32_t type, baseband_gateway_timestamp timestamp, const baseband_gateway_buffer_reader& buffer);

private:
  sensing_tap(tap_header* header, uint8_t* ring, uint64_t ring_size);

  tap_header* header;
  uint8_t*    ring;
  uint64_t    ring_size;
  uint64_t    pos = 0;
  uint64_t    seq = 0;
  std::mutex  mutex;
};

} // namespace ocudu
