// SPDX-FileCopyrightText: Copyright (C) 2021-2026 Software Radio Systems Limited
// SPDX-License-Identifier: BSD-3-Clause-Open-MPI
// Portions of this file may implement 3GPP specifications, which may be subject to additional licensing requirements.

#pragma once

#include "apps/services/remote_control/remote_command.h"
#include "nlohmann/json.hpp"
#include "ocudu/ru/ru_controller.h"

namespace ocudu {

namespace detail {

/// Reads a JSON number into \c out when it lies in [lo, hi].
inline error_type<std::string>
parse_number_in_range(double& out, const nlohmann::json& json, const char* key, double lo, double hi)
{
  auto it = json.find(key);
  if (it == json.end()) {
    return make_unexpected(fmt::format("'{}' object is missing and it is mandatory", key));
  }
  if (!it->is_number()) {
    return make_unexpected(fmt::format("'{}' object value type should be a number", key));
  }
  out = it->get<double>();
  if (out < lo || out > hi) {
    return make_unexpected(fmt::format("'{}' must be in range [{}, {}]", key, lo, hi));
  }
  return {};
}

/// Reads a non-negative JSON integer into \c out when it is at most \c hi.
inline error_type<std::string> parse_index(unsigned& out, const nlohmann::json& json, const char* key, unsigned hi)
{
  auto it = json.find(key);
  // A uint64 above INT64_MAX reads back negative here, so the lower bound also rejects it.
  if (it == json.end() || !it->is_number_integer() || it->get<int64_t>() < 0 || it->get<int64_t>() > hi) {
    return make_unexpected(fmt::format("'{}' must be an integer in range [0, {}]", key, hi));
  }
  out = static_cast<unsigned>(it->get<int64_t>());
  return {};
}

} // namespace detail

/// Remote command that sets the transmit or receive gain of one RU port.
class ru_gain_remote_command : public app_services::remote_command
{
  ru_gain_controller& controller;

public:
  explicit ru_gain_remote_command(ru_gain_controller& controller_) : controller(controller_) {}

  // See interface for documentation.
  std::string_view get_name() const override { return "ru_gain_set"; }

  // See interface for documentation.
  std::string_view get_description() const override
  {
    return "Sets the RU gain of one port: {direction: tx|rx, port, gain_db}";
  }

  // See interface for documentation.
  expected<nlohmann::json, std::string> execute(const nlohmann::json& json) override
  {
    auto dir = json.find("direction");
    if (dir == json.end() || !dir->is_string() || (*dir != "tx" && *dir != "rx")) {
      return make_unexpected("'direction' must be \"tx\" or \"rx\"");
    }
    unsigned port = 0;
    if (auto res = detail::parse_index(port, json, "port", max_port_index); !res) {
      return make_unexpected(res.error());
    }
    double gain_db = 0;
    if (auto res = detail::parse_number_in_range(gain_db, json, "gain_db", min_gain_db, max_gain_db); !res) {
      return make_unexpected(res.error());
    }
    bool ok = (*dir == "tx") ? controller.set_tx_gain(port, gain_db) : controller.set_rx_gain(port, gain_db);
    if (!ok) {
      return make_unexpected("the radio rejected the gain change or does not support it");
    }
    return {};
  }

private:
  static constexpr unsigned max_port_index = 63;
  static constexpr double   min_gain_db    = -100.0;
  static constexpr double   max_gain_db    = 100.0;
};

/// Remote command that sets the transmit time offset of one RU sector.
class ru_tx_time_offset_remote_command : public app_services::remote_command
{
  ru_tx_time_offset_controller& controller;

public:
  explicit ru_tx_time_offset_remote_command(ru_tx_time_offset_controller& controller_) : controller(controller_) {}

  // See interface for documentation.
  std::string_view get_name() const override { return "ru_tx_time_offset_set"; }

  // See interface for documentation.
  std::string_view get_description() const override
  {
    return "Sets the RU transmit time offset of one sector: {sector, offset_us}";
  }

  // See interface for documentation.
  expected<nlohmann::json, std::string> execute(const nlohmann::json& json) override
  {
    unsigned sector = 0;
    if (auto res = detail::parse_index(sector, json, "sector", max_sector_index); !res) {
      return make_unexpected(res.error());
    }
    double offset_us = 0;
    if (auto res = detail::parse_number_in_range(offset_us, json, "offset_us", -max_offset_us, max_offset_us); !res) {
      return make_unexpected(res.error());
    }
    if (!controller.set_tx_time_offset(sector, phy_time_unit::from_seconds(offset_us * 1e-6))) {
      return make_unexpected("the radio rejected the time offset or does not support it");
    }
    return {};
  }

private:
  static constexpr unsigned max_sector_index = 63;
  static constexpr double   max_offset_us    = 1000.0;
};

} // namespace ocudu
