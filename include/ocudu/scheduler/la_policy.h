// SPDX-FileCopyrightText: Copyright (C) 2021-2026 Software Radio Systems Limited
// SPDX-License-Identifier: BSD-3-Clause-Open-MPI
// Portions of this file may implement 3GPP specifications, which may be subject to additional licensing requirements.

#pragma once

#include "ocudu/ran/pci.h"
#include "ocudu/ran/sch/sch_mcs.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>

namespace ocudu {

/// \brief Link-adaptation policy hook (TOSSI RAN agentic T1 tier).
///
/// The MAC agent sets per-cell bounds on the MCS chosen by OLLA / ML link adaptation through the remote-control
/// command agent_policy_set; the scheduler applies them per UE per slot. Each cell's policy is packed into one
/// atomic word, so the scheduler reads it lock-free. In shadow mode the policy only counts the decisions it would
/// change. When the BLER over the last red_line_window_tbs transport blocks exceeds the red line, the policy disarms
/// itself and the conventional link adaptation takes over again.
namespace la_policy {

enum class mode : uint8_t { off = 0, shadow = 1, active = 2 };

/// Bounded link-adaptation policy of one cell.
struct params {
  mode md = mode::off;
  /// MCS range the final choice is clamped to.
  uint8_t dl_mcs_min = 0;
  uint8_t dl_mcs_max = 31;
  uint8_t ul_mcs_min = 0;
  uint8_t ul_mcs_max = 31;
  /// MCS steps subtracted from the OLLA / ML choice before clamping.
  uint8_t dl_mcs_backoff = 0;
  uint8_t ul_mcs_backoff = 0;
  /// BLER, in permille, above which the policy disarms itself.
  uint16_t red_line_bler_permille = 300;
};

/// Highest MCS index and backoff a policy accepts.
constexpr uint8_t max_mcs     = 31;
constexpr uint8_t max_backoff = 15;
/// Transport blocks per red-line evaluation window.
constexpr uint32_t red_line_window_tbs = 200;

/// State of a cell's policy, exported with the scheduler cell metrics.
struct cell_status {
  mode     md           = mode::off;
  uint16_t version      = 0;
  bool     reverted     = false;
  uint32_t shadow_diffs = 0;
};

class store
{
public:
  static store& instance()
  {
    static store inst;
    return inst;
  }

  /// Installs a policy for a cell and returns its version. Clears the reverted flag and the counters.
  uint16_t set(pci_t pci, const params& p)
  {
    slot&          s       = cells[pci];
    const uint16_t version = static_cast<uint16_t>(unpack_version(s.word.load(std::memory_order_relaxed)) + 1U);
    s.ok.store(0, std::memory_order_relaxed);
    s.nok.store(0, std::memory_order_relaxed);
    s.shadow_diffs.store(0, std::memory_order_relaxed);
    s.reverted.store(false, std::memory_order_relaxed);
    s.word.store(pack(p, version), std::memory_order_release);
    return version;
  }

  /// MCS for a PDSCH grant after the cell's policy.
  sch_mcs_index apply_dl(pci_t pci, sch_mcs_index mcs) { return apply(pci, mcs, true); }

  /// MCS for a PUSCH grant after the cell's policy.
  sch_mcs_index apply_ul(pci_t pci, sch_mcs_index mcs) { return apply(pci, mcs, false); }

  /// HARQ / CRC feedback of a transport block, for the red line.
  void on_feedback(pci_t pci, bool ok)
  {
    if (pci > MAX_PCI) {
      return;
    }
    slot&          s = cells[pci];
    const uint64_t w = s.word.load(std::memory_order_relaxed);
    if (unpack_mode(w) != mode::active) {
      return;
    }
    (ok ? s.ok : s.nok).fetch_add(1, std::memory_order_relaxed);
    const uint32_t nok   = s.nok.load(std::memory_order_relaxed);
    const uint32_t total = s.ok.load(std::memory_order_relaxed) + nok;
    if (total < red_line_window_tbs) {
      return;
    }
    s.ok.store(0, std::memory_order_relaxed);
    s.nok.store(0, std::memory_order_relaxed);
    if (nok * 1000U > static_cast<uint32_t>(unpack_red_line(w)) * total) {
      // Disarm, keeping the version so the agent can tell which policy tripped.
      uint64_t expected = w;
      if (s.word.compare_exchange_strong(expected, w & ~mode_mask, std::memory_order_acq_rel)) {
        s.reverted.store(true, std::memory_order_relaxed);
      }
    }
  }

  cell_status status(pci_t pci) const
  {
    if (pci > MAX_PCI) {
      return {};
    }
    const slot&    s = cells[pci];
    const uint64_t w = s.word.load(std::memory_order_acquire);
    return {unpack_mode(w),
            unpack_version(w),
            s.reverted.load(std::memory_order_relaxed),
            s.shadow_diffs.load(std::memory_order_relaxed)};
  }

private:
  struct slot {
    std::atomic<uint64_t> word{0};
    std::atomic<uint32_t> ok{0};
    std::atomic<uint32_t> nok{0};
    std::atomic<uint32_t> shadow_diffs{0};
    std::atomic<bool>     reverted{false};
  };

  // Word layout: mode[0:2) dl_min[2:7) dl_max[7:12) ul_min[12:17) ul_max[17:22) dl_backoff[22:26) ul_backoff[26:30)
  // red_line_permille[30:40) version[40:56).
  static constexpr uint64_t mode_mask = 0x3;

  static uint64_t pack(const params& p, uint16_t version)
  {
    return static_cast<uint64_t>(p.md) | (uint64_t{p.dl_mcs_min} & 0x1f) << 2 | (uint64_t{p.dl_mcs_max} & 0x1f) << 7 |
           (uint64_t{p.ul_mcs_min} & 0x1f) << 12 | (uint64_t{p.ul_mcs_max} & 0x1f) << 17 |
           (uint64_t{p.dl_mcs_backoff} & 0xf) << 22 | (uint64_t{p.ul_mcs_backoff} & 0xf) << 26 |
           (uint64_t{p.red_line_bler_permille} & 0x3ff) << 30 | uint64_t{version} << 40;
  }
  static mode     unpack_mode(uint64_t w) { return static_cast<mode>(w & mode_mask); }
  static uint16_t unpack_version(uint64_t w) { return static_cast<uint16_t>(w >> 40); }
  static uint16_t unpack_red_line(uint64_t w) { return static_cast<uint16_t>((w >> 30) & 0x3ff); }

  sch_mcs_index apply(pci_t pci, sch_mcs_index mcs, bool dl)
  {
    if (pci > MAX_PCI) {
      return mcs;
    }
    slot&          s  = cells[pci];
    const uint64_t w  = s.word.load(std::memory_order_acquire);
    const mode     md = unpack_mode(w);
    if (md == mode::off) {
      return mcs;
    }
    const int lo      = static_cast<int>((w >> (dl ? 2 : 12)) & 0x1f);
    const int hi      = static_cast<int>((w >> (dl ? 7 : 17)) & 0x1f);
    const int backoff = static_cast<int>((w >> (dl ? 22 : 26)) & 0xf);
    const int chosen  = std::clamp(static_cast<int>(mcs.value()) - backoff, lo, std::max(lo, hi));
    const sch_mcs_index out{static_cast<uint8_t>(chosen)};
    if (md == mode::shadow) {
      if (out != mcs) {
        s.shadow_diffs.fetch_add(1, std::memory_order_relaxed);
      }
      return mcs;
    }
    return out;
  }

  std::array<slot, MAX_PCI + 1> cells;
};

} // namespace la_policy
} // namespace ocudu
