// SPDX-FileCopyrightText: 2026 TOSSI Foundation
// SPDX-License-Identifier: Apache-2.0

#pragma once

#include <string>
#include <vector>

namespace ocudu {

/// \brief Monostatic sensing of the gNB (the sensing section).
///
/// The lower PHY copies its transmitted and received baseband into a ring (sensing_tap), and the sensing function, a
/// library loaded into the gNB process, senses on it and reports Level C points to the SenF over Ns.
struct sensing_appconfig {
  bool enabled = false;
  /// Sensing function library (TOSSI SenF repository, cmd/ocudu-sensing).
  std::string library = "libsenf_sensing.so";
  /// SenF Ns endpoint, and the local address of the SCTP association (empty: any).
  std::string senf_addr;
  unsigned    senf_port = 38500;
  std::string bind_addr;
  /// Ring of the sensing tap, MiB, and an optional shared memory file of it (to also read it from another process).
  unsigned    ring_size_mb = 256;
  std::string tap_file;
  /// Receive array: array_nv rows of array_nh columns; receive port u is column u mod array_nh, row u / array_nh.
  unsigned array_nh = 1;
  unsigned array_nv = 1;
  /// Position and boresight (degrees counter clockwise from North) of the TRP.
  double latitude    = 0;
  double longitude   = 0;
  double height_m    = 0;
  double bearing_deg = 0;
  /// Calibration: per receive port phase correction (degrees) and the radio's TX to RX delay as metres of range.
  std::vector<double> port_phase_deg;
  double              range_offset_m = 0;
  /// Detections of every CPI (JSON lines) and the sensing log (empty: standard output).
  std::string dets_file;
  std::string log_file;
  /// Threads the sensing function may run at once.
  unsigned threads = 4;
};

} // namespace ocudu
