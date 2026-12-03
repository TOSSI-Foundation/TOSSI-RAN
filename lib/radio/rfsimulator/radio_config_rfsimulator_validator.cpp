// SPDX-FileCopyrightText: Copyright (C) 2021-2026 Software Radio Systems Limited
// SPDX-FileCopyrightText: 2026 TOSSI Foundation
// SPDX-License-Identifier: BSD-3-Clause-Open-MPI

#include "radio_config_rfsimulator_validator.h"
#include "rfsim_shim.h"
#include "fmt/base.h"
#include <cmath>

using namespace ocudu;

static bool validate_stream(const radio_configuration::stream& stream)
{
  if (stream.channels.empty()) {
    fmt::print("Streams must contain at least one channel.\n");
    return false;
  }

  for (const radio_configuration::channel& channel : stream.channels) {
    if (!channel.args.empty()) {
      fmt::print("Per-channel arguments are not supported by the rfsimulator radio. Use device_args.\n");
      return false;
    }
  }

  if (!stream.args.empty()) {
    fmt::print("Stream arguments are not supported by the rfsimulator radio. Use device_args.\n");
    return false;
  }

  return true;
}

bool radio_config_rfsimulator_validator::is_configuration_valid(const radio_configuration::radio& config) const
{
  if (config.clock.clock != radio_configuration::clock_sources::source::DEFAULT ||
      config.clock.sync != radio_configuration::clock_sources::source::DEFAULT) {
    fmt::print("Only 'default' clock and sync sources are available with the rfsimulator radio.\n");
    return false;
  }

  // One rfsimulator connection per stream, each carrying one cell in both directions.
  if (config.tx_streams.empty() || (config.tx_streams.size() != config.rx_streams.size()) ||
      (config.tx_streams.size() > RFSIM_SHIM_MAX_STREAMS)) {
    fmt::print("The rfsimulator radio needs between 1 and {} streams, with as many transmit as receive streams.\n",
               RFSIM_SHIM_MAX_STREAMS);
    return false;
  }

  for (unsigned i_stream = 0, e = config.tx_streams.size(); i_stream != e; ++i_stream) {
    if (!validate_stream(config.tx_streams[i_stream]) || !validate_stream(config.rx_streams[i_stream])) {
      return false;
    }
  }

  if (!std::isnormal(config.sampling_rate_Hz) || (config.sampling_rate_Hz < 0.0)) {
    fmt::print("The sampling rate must be positive, non-zero, NAN nor infinite.\n");
    return false;
  }

  if (config.otw_format != radio_configuration::over_the_wire_format::DEFAULT &&
      config.otw_format != radio_configuration::over_the_wire_format::SC16) {
    fmt::print("The rfsimulator radio transports 16-bit complex samples only.\n");
    return false;
  }

  if (config.tx_mode != radio_configuration::transmission_mode::continuous) {
    fmt::print("Discontinuous transmission modes are not supported by the rfsimulator radio.\n");
    return false;
  }

  return true;
}
