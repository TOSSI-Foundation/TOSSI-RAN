// SPDX-FileCopyrightText: 2026 TOSSI Foundation
// SPDX-License-Identifier: Apache-2.0

#include "apps/services/sensing/sensing_appconfig_cli11_schema.h"
#include "apps/services/sensing/sensing_appconfig.h"
#include "ocudu/support/cli11_utils.h"

using namespace ocudu;

void ocudu::configure_cli11_with_sensing_appconfig_schema(CLI::App& app, sensing_appconfig& config)
{
  CLI::App* s = add_subcommand(app, "sensing", "Monostatic sensing configuration")->configurable();
  add_option(*s, "--enabled", config.enabled, "Enables monostatic sensing")->always_capture_default();
  add_option(*s, "--library", config.library, "Sensing function library")->capture_default_str();
  add_option(*s, "--senf_addr", config.senf_addr, "SenF Ns address");
  add_option(*s, "--senf_port", config.senf_port, "SenF Ns SCTP port")
      ->capture_default_str()
      ->check(CLI::Range(1, 65535));
  add_option(*s, "--bind_addr", config.bind_addr, "Local address of the Ns association");
  add_option(*s, "--ppid", config.ppid, "SCTP payload protocol identifier of NsAP")->capture_default_str();
  add_option(*s, "--dscp", config.dscp, "DSCP of the Ns packets (0: unmarked)")
      ->capture_default_str()
      ->check(CLI::Range(0, 63));
  add_option(*s, "--area_radius_m", config.area_radius_m, "Supported sensing area: radius around the TRP, m")
      ->capture_default_str()
      ->check(CLI::Range(50.0, 3276750.0));
  add_option(*s, "--area_min_altitude_m", config.area_min_altitude_m, "Supported sensing area: lowest altitude, m")
      ->capture_default_str();
  add_option(*s, "--area_max_altitude_m", config.area_max_altitude_m, "Supported sensing area: highest altitude, m")
      ->capture_default_str();
  add_option(*s, "--position_uncertainty_m", config.position_uncertainty_m, "TRP position uncertainty (68 %), m")
      ->capture_default_str()
      ->check(CLI::Range(0.0, 1000.0));
  add_option(*s, "--ring_size_mb", config.ring_size_mb, "Sensing tap ring size, MiB")
      ->capture_default_str()
      ->check(CLI::Range(16, 4096));
  add_option(*s, "--tap_file", config.tap_file, "Also share the ring as this shared memory file");
  add_option(*s, "--array_nh", config.array_nh, "Receive array columns")->capture_default_str()->check(CLI::Range(1, 64));
  add_option(*s, "--array_nv", config.array_nv, "Receive array rows")->capture_default_str()->check(CLI::Range(1, 64));
  add_option(*s, "--latitude", config.latitude, "TRP latitude, degrees")->check(CLI::Range(-90.0, 90.0));
  add_option(*s, "--longitude", config.longitude, "TRP longitude, degrees")->check(CLI::Range(-180.0, 180.0));
  add_option(*s, "--height_m", config.height_m, "TRP height above the ellipsoid, m");
  add_option(*s, "--bearing_deg", config.bearing_deg, "Boresight, degrees counter clockwise from North");
  add_option(*s, "--port_phase_deg", config.port_phase_deg, "Receive port phase corrections, degrees");
  add_option(*s, "--range_offset_m", config.range_offset_m, "Metres subtracted from every range (TX to RX delay)");
  add_option(*s, "--dets_file", config.dets_file, "File for the detections of every CPI (JSON lines)");
  add_option(*s, "--log_file", config.log_file, "Sensing log file (default standard output)");
  add_option(*s, "--threads", config.threads, "Threads of the sensing function")
      ->capture_default_str()
      ->check(CLI::Range(1, 256));
}
