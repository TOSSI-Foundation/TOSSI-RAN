// SPDX-FileCopyrightText: Copyright (C) 2021-2026 Software Radio Systems Limited
// SPDX-FileCopyrightText: 2026 TOSSI Foundation
// SPDX-License-Identifier: BSD-3-Clause-Open-MPI

// Class-A PUSCH hooks are not ported to this tree: they depend on the dApp platform's reworked PUSCH demodulator and
// CUDA resource grids. Without a target the hook provider keeps the stock channel estimator and demodulator, so these
// factories hand the fallback back and the native target constructors report "unavailable" with a null target.

#include "ocudu/phy/upper/dapp/pusch_dapp_channel_estimator.h"
#include "ocudu/phy/upper/dapp/pusch_dapp_demodulator.h"

using namespace ocudu;

std::shared_ptr<pusch_demodulator_factory>
ocudu::create_pusch_dapp_demodulator_factory(std::shared_ptr<pusch_demodulator_factory> fallback,
                                             std::shared_ptr<pusch_dapp_demodulator_target>,
                                             std::shared_ptr<pseudo_random_generator_factory>,
                                             std::shared_ptr<demodulation_mapper_factory>,
                                             pusch_dapp_demodulator_config,
                                             std::shared_ptr<pusch_dapp_channel_estimator_target>) noexcept
{
  return fallback;
}

std::shared_ptr<dmrs_pusch_estimator_factory>
ocudu::create_pusch_dapp_channel_estimator_factory(std::shared_ptr<dmrs_pusch_estimator_factory> fallback,
                                                   std::shared_ptr<pusch_dapp_channel_estimator_target>,
                                                   std::shared_ptr<pseudo_random_generator_factory>,
                                                   std::shared_ptr<low_papr_sequence_generator_factory>,
                                                   pusch_dapp_channel_estimator_config) noexcept
{
  return fallback;
}

std::shared_ptr<pusch_dapp_channel_estimator_target>
ocudu::create_native_pusch_dapp_channel_estimator_target(std::shared_ptr<dapp::native_hook_point>) noexcept
{
  return nullptr;
}

std::shared_ptr<pusch_dapp_channel_estimator_target>
ocudu::create_native_pusch_dapp_channel_estimator_target(std::vector<std::shared_ptr<dapp::native_hook_point>>,
                                                         std::shared_ptr<const dapp::pusch_route_table>) noexcept
{
  return nullptr;
}

std::shared_ptr<pusch_dapp_demodulator_target>
ocudu::create_native_pusch_dapp_demodulator_target(std::shared_ptr<dapp::native_hook_point>,
                                                   std::shared_ptr<dapp::native_hook_point>) noexcept
{
  return nullptr;
}

std::shared_ptr<pusch_dapp_demodulator_target>
ocudu::create_native_pusch_dapp_demodulator_target(std::vector<std::shared_ptr<dapp::native_hook_point>>,
                                                   std::vector<std::shared_ptr<dapp::native_hook_point>>,
                                                   std::shared_ptr<const dapp::pusch_route_table>) noexcept
{
  return nullptr;
}
