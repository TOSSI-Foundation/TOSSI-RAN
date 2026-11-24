// SPDX-FileCopyrightText: 2026 TOSSI Foundation
// SPDX-License-Identifier: Apache-2.0

#include "ocudu/phy/lower/sensing_tap.h"
#include "ocudu/support/ocudu_assert.h"
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <new>
#include <string>
#include <sys/mman.h>
#include <unistd.h>

using namespace ocudu;

static constexpr uint64_t header_bytes  = 4096;
static constexpr uint32_t record_magic  = 0x53454e53;
static constexpr uint64_t record_header = sizeof(sensing_tap::tap_record_header);

static_assert(sizeof(sensing_tap::tap_header) <= header_bytes, "tap header too large");
static_assert(sizeof(sensing_tap::tap_record_header) == 32, "record header must be 32 bytes");

static_assert(sizeof(std::atomic<double>) == 8 && std::atomic<double>::is_always_lock_free, "srate_Hz must be 8 bytes");
static_assert(offsetof(sensing_tap::tap_header, srate_Hz) == 24 && offsetof(sensing_tap::tap_header, write_pos) == 32 &&
                  offsetof(sensing_tap::tap_header, sfn0_timestamp) == 48 &&
                  offsetof(sensing_tap::tap_header, sfn0_known) == 56,
              "tap header layout read by the sensing function");

/// Maps header and ring: anonymous memory of this process when path is empty, else the shared memory file.
static void* map_ring(const std::string& path, uint64_t ring_size)
{
  if (path.empty()) {
    void* m = ::mmap(nullptr, header_bytes + ring_size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    return m == MAP_FAILED ? nullptr : m;
  }
  int fd = ::open(path.c_str(), O_RDWR | O_CREAT | O_TRUNC, 0644);
  if (fd < 0 || ::ftruncate(fd, header_bytes + ring_size) != 0) {
    if (fd >= 0) {
      ::close(fd);
    }
    return nullptr;
  }
  void* m = ::mmap(nullptr, header_bytes + ring_size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
  ::close(fd);
  return m == MAP_FAILED ? nullptr : m;
}

static std::atomic<sensing_tap*> created{nullptr};

sensing_tap* sensing_tap::create(uint64_t ring_size_MB, const std::string& file)
{
  if (created.load(std::memory_order_acquire) != nullptr || ring_size_MB == 0) {
    return nullptr;
  }
  uint64_t ring_size = ring_size_MB << 20;
  void*    m         = map_ring(file, ring_size);
  if (m == nullptr) {
    std::fprintf(stderr, "sensing tap: cannot map %llu MB%s%s\n",
                 (unsigned long long)ring_size_MB,
                 file.empty() ? "" : " in ",
                 file.c_str());
    return nullptr;
  }
  auto* h = new (m) tap_header{};
  std::memcpy(h->magic, "OCSTAP01", 8);
  h->version     = 2;
  h->header_size = header_bytes;
  h->ring_size   = ring_size;
  h->srate_Hz.store(0, std::memory_order_relaxed);
  h->write_pos.store(0, std::memory_order_relaxed);
  h->sfn0_timestamp.store(0, std::memory_order_relaxed);
  h->sfn0_known.store(0, std::memory_order_relaxed);
  h->records.store(0, std::memory_order_release);
  auto* tap = new sensing_tap(h, static_cast<uint8_t*>(m) + header_bytes, ring_size);
  created.store(tap, std::memory_order_release);
  return tap;
}

sensing_tap* sensing_tap::get(double srate_Hz)
{
  sensing_tap* tap = created.load(std::memory_order_acquire);
  if (tap == nullptr) {
    // Without a sensing section: the shared memory file of OCUDU_SENSING_TAP, made once.
    static sensing_tap* from_env = []() -> sensing_tap* {
      const char* path = std::getenv("OCUDU_SENSING_TAP");
      if (path == nullptr || path[0] == '\0') {
        return nullptr;
      }
      uint64_t mb = 256;
      if (const char* s = std::getenv("OCUDU_SENSING_TAP_MB")) {
        mb = std::strtoull(s, nullptr, 10);
        if (mb == 0) {
          mb = 256;
        }
      }
      return create(mb, path);
    }();
    tap = from_env;
    if (tap == nullptr) {
      return nullptr;
    }
  }
  if (!tap->srate_set.load(std::memory_order_relaxed) && !tap->srate_set.exchange(true)) {
    tap->header->srate_Hz.store(srate_Hz, std::memory_order_release);
    std::fprintf(stderr, "sensing tap: ring %llu MB, %.3f Msps\n", (unsigned long long)(tap->ring_size >> 20), srate_Hz / 1e6);
  }
  return tap;
}

uint64_t sensing_tap::memory_size() const
{
  return header_bytes + ring_size;
}

sensing_tap::sensing_tap(tap_header* header_, uint8_t* ring_, uint64_t ring_size_) :
  header(header_), ring(ring_), ring_size(ring_size_)
{
}

void sensing_tap::write(uint32_t type, baseband_gateway_timestamp timestamp, const baseband_gateway_buffer_reader& buffer)
{
  unsigned nof_channels = buffer.get_nof_channels();
  unsigned nof_samples  = buffer.get_nof_samples();
  uint64_t data_bytes   = uint64_t(nof_channels) * nof_samples * sizeof(ci16_t);
  uint64_t len          = record_header + ((data_bytes + 7) & ~uint64_t(7));
  if (len > ring_size / 4) {
    return;
  }

  std::lock_guard<std::mutex> lock(mutex);
  uint64_t                    off = pos % ring_size;
  if (off + len > ring_size) {
    // Skip to the start of the ring, marking the skipped space as padding when a record header fits.
    if (ring_size - off >= record_header) {
      tap_record_header pad = {record_magic, type_pad, 0, 0, 0, seq};
      std::memcpy(ring + off, &pad, record_header);
    }
    pos += ring_size - off;
    off = 0;
  }
  tap_record_header rh = {record_magic, type, timestamp, nof_samples, nof_channels, seq++};
  std::memcpy(ring + off, &rh, record_header);
  uint8_t* data = ring + off + record_header;
  for (unsigned ch = 0; ch != nof_channels; ++ch) {
    span<const ci16_t> samples = buffer.get_channel_buffer(ch);
    std::memcpy(data, samples.data(), nof_samples * sizeof(ci16_t));
    data += nof_samples * sizeof(ci16_t);
  }
  pos += len;
  header->records.fetch_add(1, std::memory_order_relaxed);
  header->write_pos.store(pos, std::memory_order_release);
}
