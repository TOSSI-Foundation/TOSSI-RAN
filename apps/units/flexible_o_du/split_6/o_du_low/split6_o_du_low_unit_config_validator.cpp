// SPDX-FileCopyrightText: Copyright (C) 2021-2026 Software Radio Systems Limited
// SPDX-License-Identifier: BSD-3-Clause-Open-MPI
// Portions of this file may implement 3GPP specifications, which may be subject to additional licensing requirements.

#include "split6_o_du_low_unit_config_validator.h"
#include "apps/units/flexible_o_du/o_du_low/du_low_config_validator.h"

using namespace ocudu;

bool ocudu::validate_split6_o_du_low_unit_config(const split6_o_du_low_unit_config& config)
{
  if (auto* ru = std::get_if<ru_sdr_unit_config>(&config.ru_cfg)) {
    // zmq (and sionna over zmq) need per-channel socket addresses that split 6 never plumbs through; the
    // rfsimulator (and sionna over it) needs none, so it is allowed and handled as a blocking radio driver instead.
    if (needs_zmq_channel_ports(ru->device_driver, ru->device_arguments)) {
      fmt::println("Split 6 O-DU low does not support simulation driver '{}'", ru->device_driver);
      return false;
    }
  }

  return true;
}
