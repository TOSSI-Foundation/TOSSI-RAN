// SPDX-FileCopyrightText: 2026 TOSSI Foundation
// SPDX-License-Identifier: Apache-2.0

#pragma once

#include "apps/services/sensing/sensing_appconfig.h"
#include <memory>
#include <string>

namespace ocudu {

class sensing_tap;

namespace app_services {

/// What the sensing function needs to know of the gNB and its cell.
struct sensing_gnb_info {
  unsigned    gnb_id;
  unsigned    gnb_id_bit_length;
  std::string ran_node_name;
  /// PLMN of the gNB (MCC and MNC digits); the SenF is in the same PLMN (TS 23.137 4.1).
  std::string plmn;
  /// Numerology and resource blocks of the cell whose baseband the tap carries.
  unsigned numerology;
  unsigned nof_prbs;
  /// Receive antennas of the cell.
  unsigned nof_antennas_ul;
};

/// \brief Monostatic sensing inside the gNB process.
///
/// create() makes the sensing tap's ring and loads the sensing function library; it must run before the lower PHY
/// starts. start() hands the library the ring and the configuration: from then on it senses and talks Ns to the SenF
/// on its own threads. The gNB's real time threads only write the ring; they never call the library.
class sensing_service
{
public:
  /// Returns nullptr when sensing is disabled, or on an error (printed).
  static std::unique_ptr<sensing_service> create(const sensing_appconfig& cfg, bool& error);

  ~sensing_service();

  /// Starts the sensing function. Returns false on an error (printed); the gNB carries on without sensing.
  bool start(const sensing_gnb_info& info);

  /// Stops the sensing function and closes its Ns association.
  void stop();

private:
  sensing_service(const sensing_appconfig& cfg, sensing_tap& tap, void* start_fn, void* stop_fn);

  using start_func = int (*)(void*, uint64_t, const char*);
  using stop_func  = void (*)();

  sensing_appconfig cfg;
  sensing_tap&      tap;
  start_func        start_fn;
  stop_func         stop_fn;
  bool              running = false;
};

} // namespace app_services
} // namespace ocudu
