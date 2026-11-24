// SPDX-FileCopyrightText: 2026 TOSSI Foundation
// SPDX-License-Identifier: Apache-2.0

#pragma once

#include "CLI/CLI11.hpp"

namespace ocudu {

struct sensing_appconfig;

/// Configures the given CLI11 application with the sensing section.
void configure_cli11_with_sensing_appconfig_schema(CLI::App& app, sensing_appconfig& config);

} // namespace ocudu
