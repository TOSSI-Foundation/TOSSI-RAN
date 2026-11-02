// SPDX-FileCopyrightText: Copyright (C) 2021-2026 Software Radio Systems Limited
// SPDX-License-Identifier: BSD-3-Clause-Open-MPI
// Portions of this file may implement 3GPP specifications, which may be subject to additional licensing requirements.

#include "apps/units/flexible_o_du/o_du_high/du_high/commands/du_high_remote_commands.h"
#include "ocudu/du/du_high/du_manager/du_configurator.h"
#include "ocudu/scheduler/la_policy.h"
#include "ocudu/support/async/async_task.h"
#include <cstdint>
#include <gtest/gtest.h>
#include <limits>
#include <nlohmann/json.hpp>

using namespace ocudu;

namespace {

/// Dummy du_configurator that records the last request received.
class capturing_du_configurator : public odu::du_configurator
{
public:
  std::optional<odu::du_param_config_request> last_req;
  bool                                        next_response_success = true;

  async_task<odu::du_mac_sched_control_config_response>
  configure_ue_mac_scheduler(const odu::du_mac_sched_control_config&) override
  {
    return launch_async([](coro_context<async_task<odu::du_mac_sched_control_config_response>>& ctx) {
      CORO_BEGIN(ctx);
      CORO_RETURN(odu::du_mac_sched_control_config_response{});
    });
  }

  odu::du_param_config_response handle_sync_operator_config(const odu::du_param_config_request& req) override
  {
    last_req = req;
    return odu::du_param_config_response{next_response_success};
  }

  async_task<odu::du_param_config_response> handle_operator_config(const odu::du_param_config_request&,
                                                                   task_executor&) override
  {
    return launch_async([](coro_context<async_task<odu::du_param_config_response>>& ctx) {
      CORO_BEGIN(ctx);
      CORO_RETURN(odu::du_param_config_response{});
    });
  }

  void handle_ntn_param_update(odu::du_ntn_param_update_request) override {}

  std::optional<odu::du_mac_sched_control_config> last_ue_req;
  odu::du_mac_sched_control_config_response       next_ue_response{true, true, true};

  odu::du_mac_sched_control_config_response
  handle_sync_ue_mac_scheduler_config(const odu::du_mac_sched_control_config& req) override
  {
    last_ue_req = req;
    return next_ue_response;
  }
};

/// Build a minimal valid cell skeleton (plmn, nci) with an empty sib section that the caller fills in.
nlohmann::json make_cell_skeleton()
{
  nlohmann::json cell;
  cell["plmn"] = "001001";
  cell["nci"]  = uint64_t{6733824}; // must be unsigned — adapter checks is_number_unsigned()
  return cell;
}

/// Wrap a cell object into the top-level {"cells": [...]} payload.
nlohmann::json wrap(nlohmann::json cell)
{
  nlohmann::json req;
  req["cells"] = nlohmann::json::array({std::move(cell)});
  return req;
}

/// Build a SIB2 content object with the three bounded_integer fields the boundary tests vary,
/// and stable defaults for the rest.
nlohmann::json sib2_content_with(int q_rx_lev_min, int thresh_low_p, int reselect_prio)
{
  return {{"q_hyst_db", 4},
          {"thresh_serving_low_p", thresh_low_p},
          {"cell_reselection_priority", reselect_prio},
          {"q_rx_lev_min", q_rx_lev_min},
          {"s_intra_search_p", 31},
          {"t_reselection_nr", 1}};
}

/// Build a SIB3 'intra_freq_neigh_cell_list' array with `count` distinct entries (PCI max is 1007).
nlohmann::json make_neigh_cell_list(unsigned count)
{
  nlohmann::json arr = nlohmann::json::array();
  for (unsigned i = 0; i != count; ++i) {
    arr.push_back({{"pci", i}, {"q_offset_cell", 0}});
  }
  return arr;
}

/// Build a SIB3 'intra_freq_excluded_cell_list' array with `count` distinct entries.
nlohmann::json make_excluded_cell_list(unsigned count)
{
  nlohmann::json arr = nlohmann::json::array();
  for (unsigned i = 0; i != count; ++i) {
    arr.push_back({{"pci_start", i}, {"range", 4}});
  }
  return arr;
}

/// Build a SIB4 'inter_freq_carrier_freq_list' array with `count` distinct entries.
nlohmann::json make_carrier_list(unsigned count)
{
  nlohmann::json arr = nlohmann::json::array();
  for (unsigned i = 0; i != count; ++i) {
    arr.push_back({{"arfcn", 620000 + i},
                   {"ssb_scs", 30},
                   {"derive_ssb_index_from_cell", true},
                   {"q_rx_lev_min", -70},
                   {"thresh_x_high_p", 16},
                   {"thresh_x_low_p", 4}});
  }
  return arr;
}

} // namespace

// Happy path — valid SIB2/SIB3/SIB4 payloads produce the right variant.

TEST(sib_update_remote_command, valid_sib2_request_builds_sib2_variant)
{
  capturing_du_configurator mock;
  sib_update_remote_command cmd{mock};

  auto cell   = make_cell_skeleton();
  cell["sib"] = {{"type", "sib2"},
                 {"content",
                  {{"q_hyst_db", 4},
                   {"thresh_serving_low_p", 14},
                   {"cell_reselection_priority", 4},
                   {"q_rx_lev_min", -70},
                   {"s_intra_search_p", 31},
                   {"t_reselection_nr", 1}}}};

  auto res = cmd.execute(wrap(cell));
  ASSERT_TRUE(res.has_value()) << res.error();

  ASSERT_TRUE(mock.last_req.has_value());
  ASSERT_EQ(mock.last_req->cells.size(), 1U);
  const auto& cell_cfg = mock.last_req->cells[0];
  ASSERT_TRUE(cell_cfg.nr_cgi.has_value());
  ASSERT_TRUE(cell_cfg.new_sys_info.has_value());
  ASSERT_TRUE(std::holds_alternative<sib2_info>(*cell_cfg.new_sys_info));

  const auto& sib2 = std::get<sib2_info>(*cell_cfg.new_sys_info);
  EXPECT_EQ(static_cast<int>(sib2.q_hyst), 4);
  EXPECT_EQ(sib2.thresh_serving_low_p.value(), 14);
  EXPECT_EQ(sib2.cell_reselection_priority.value(), 4);
  EXPECT_EQ(sib2.q_rx_lev_min.value(), -70);
  EXPECT_EQ(sib2.s_intra_search_p.value(), 31);
  EXPECT_EQ(sib2.t_reselection_nr.value(), 1);
}

TEST(sib_update_remote_command, valid_sib3_request_builds_neighbor_and_excluded_lists)
{
  capturing_du_configurator mock;
  sib_update_remote_command cmd{mock};

  auto cell   = make_cell_skeleton();
  cell["sib"] = {{"type", "sib3"},
                 {"content",
                  {{"intra_freq_neigh_cell_list",
                    nlohmann::json::array({{{"pci", 47}, {"q_offset_cell", 0}}, {{"pci", 48}, {"q_offset_cell", -2}}})},
                   {"intra_freq_excluded_cell_list", nlohmann::json::array({{{"pci_start", 100}, {"range", 4}}})}}}};

  auto res = cmd.execute(wrap(cell));
  ASSERT_TRUE(res.has_value()) << res.error();

  ASSERT_TRUE(mock.last_req.has_value());
  const auto& cell_cfg = mock.last_req->cells[0];
  ASSERT_TRUE(cell_cfg.new_sys_info.has_value());
  ASSERT_TRUE(std::holds_alternative<sib3_info>(*cell_cfg.new_sys_info));

  const auto& sib3 = std::get<sib3_info>(*cell_cfg.new_sys_info);
  ASSERT_EQ(sib3.intra_freq_neigh_cell_list.size(), 2U);
  EXPECT_EQ(sib3.intra_freq_neigh_cell_list[0].pci, 47);
  EXPECT_EQ(static_cast<int>(sib3.intra_freq_neigh_cell_list[0].q_offset_cell), 0);
  EXPECT_EQ(sib3.intra_freq_neigh_cell_list[1].pci, 48);
  EXPECT_EQ(static_cast<int>(sib3.intra_freq_neigh_cell_list[1].q_offset_cell), -2);

  ASSERT_EQ(sib3.intra_freq_excluded_cell_list.size(), 1U);
  EXPECT_EQ(sib3.intra_freq_excluded_cell_list[0].start, 100);
  EXPECT_EQ(static_cast<int>(sib3.intra_freq_excluded_cell_list[0].size), 4);
}

TEST(sib_update_remote_command, valid_sib4_request_builds_inter_freq_carrier_list)
{
  capturing_du_configurator mock;
  sib_update_remote_command cmd{mock};

  auto cell   = make_cell_skeleton();
  cell["sib"] = {{"type", "sib4"},
                 {"content",
                  {{"inter_freq_carrier_freq_list",
                    nlohmann::json::array({{{"arfcn", 649632},
                                            {"ssb_scs", 30},
                                            {"derive_ssb_index_from_cell", true},
                                            {"q_rx_lev_min", -70},
                                            {"thresh_x_high_p", 16},
                                            {"thresh_x_low_p", 4},
                                            {"q_offset_freq", 0}}})}}}};

  auto res = cmd.execute(wrap(cell));
  ASSERT_TRUE(res.has_value()) << res.error();

  const auto& sib4 = std::get<sib4_info>(*mock.last_req->cells[0].new_sys_info);
  ASSERT_EQ(sib4.inter_freq_carrier_freq_list.size(), 1U);
  const auto& carrier = sib4.inter_freq_carrier_freq_list[0];
  EXPECT_EQ(carrier.arfcn, 649632U);
  EXPECT_EQ(carrier.ssb_scs, subcarrier_spacing::kHz30);
  EXPECT_TRUE(carrier.derive_ssb_index_from_cell);
  EXPECT_EQ(carrier.q_rx_lev_min.value(), -70);
  EXPECT_EQ(carrier.thresh_x_high_p.value(), 16);
  EXPECT_EQ(carrier.thresh_x_low_p.value(), 4);
}

TEST(sib_update_remote_command, sib4_omitting_optional_q_offset_freq_defaults_to_db0)
{
  capturing_du_configurator mock;
  sib_update_remote_command cmd{mock};

  auto cell   = make_cell_skeleton();
  cell["sib"] = {{"type", "sib4"},
                 {"content",
                  {{"inter_freq_carrier_freq_list",
                    nlohmann::json::array({{{"arfcn", 649632},
                                            {"ssb_scs", 30},
                                            {"derive_ssb_index_from_cell", false},
                                            {"q_rx_lev_min", -68},
                                            {"thresh_x_high_p", 18},
                                            {"thresh_x_low_p", 6}}})}}}};

  auto res = cmd.execute(wrap(cell));
  ASSERT_TRUE(res.has_value()) << res.error();

  const auto& sib4 = std::get<sib4_info>(*mock.last_req->cells[0].new_sys_info);
  EXPECT_EQ(sib4.inter_freq_carrier_freq_list[0].q_offset_freq, q_offset_range_t::db0);
}

// Top-level validation errors.

TEST(sib_update_remote_command, missing_cells_returns_error)
{
  capturing_du_configurator mock;
  sib_update_remote_command cmd{mock};

  auto res = cmd.execute(nlohmann::json::object());
  ASSERT_FALSE(res.has_value());
  EXPECT_NE(res.error().find("cells"), std::string::npos) << "actual: " << res.error();
  EXPECT_FALSE(mock.last_req.has_value());
}

TEST(sib_update_remote_command, cells_not_array_returns_error)
{
  capturing_du_configurator mock;
  sib_update_remote_command cmd{mock};

  nlohmann::json req;
  req["cells"] = "not an array";

  auto res = cmd.execute(req);
  ASSERT_FALSE(res.has_value());
  EXPECT_NE(res.error().find("array"), std::string::npos) << "actual: " << res.error();
}

TEST(sib_update_remote_command, empty_cells_array_returns_error)
{
  capturing_du_configurator mock;
  sib_update_remote_command cmd{mock};

  nlohmann::json req;
  req["cells"] = nlohmann::json::array();

  auto res = cmd.execute(req);
  ASSERT_FALSE(res.has_value());
}

// Cell-level validation errors.

TEST(sib_update_remote_command, missing_plmn_returns_error)
{
  capturing_du_configurator mock;
  sib_update_remote_command cmd{mock};

  nlohmann::json cell;
  cell["nci"] = uint64_t{6733824};
  cell["sib"] = {{"type", "sib2"}, {"content", nlohmann::json::object()}};

  auto res = cmd.execute(wrap(cell));
  ASSERT_FALSE(res.has_value());
  EXPECT_NE(res.error().find("plmn"), std::string::npos) << "actual: " << res.error();
}

TEST(sib_update_remote_command, missing_nci_returns_error)
{
  capturing_du_configurator mock;
  sib_update_remote_command cmd{mock};

  nlohmann::json cell;
  cell["plmn"] = "001001";
  cell["sib"]  = {{"type", "sib2"}, {"content", nlohmann::json::object()}};

  auto res = cmd.execute(wrap(cell));
  ASSERT_FALSE(res.has_value());
  EXPECT_NE(res.error().find("nci"), std::string::npos) << "actual: " << res.error();
}

TEST(sib_update_remote_command, invalid_plmn_string_returns_error)
{
  capturing_du_configurator mock;
  sib_update_remote_command cmd{mock};

  auto cell    = make_cell_skeleton();
  cell["plmn"] = "BADPLMN";
  cell["sib"]  = {{"type", "sib2"}, {"content", nlohmann::json::object()}};

  auto res = cmd.execute(wrap(cell));
  ASSERT_FALSE(res.has_value());
  EXPECT_NE(res.error().find("PLMN"), std::string::npos) << "actual: " << res.error();
}

// SIB-level validation errors.

TEST(sib_update_remote_command, missing_sib_object_returns_error)
{
  capturing_du_configurator mock;
  sib_update_remote_command cmd{mock};

  auto res = cmd.execute(wrap(make_cell_skeleton()));
  ASSERT_FALSE(res.has_value());
  EXPECT_NE(res.error().find("sib"), std::string::npos) << "actual: " << res.error();
}

TEST(sib_update_remote_command, unknown_sib_type_returns_error)
{
  capturing_du_configurator mock;
  sib_update_remote_command cmd{mock};

  auto cell   = make_cell_skeleton();
  cell["sib"] = {{"type", "sib99"}, {"content", nlohmann::json::object()}};

  auto res = cmd.execute(wrap(cell));
  ASSERT_FALSE(res.has_value());
  EXPECT_NE(res.error().find("sib99"), std::string::npos) << "actual: " << res.error();
}

TEST(sib_update_remote_command, sib_type_not_string_returns_error)
{
  capturing_du_configurator mock;
  sib_update_remote_command cmd{mock};

  auto cell   = make_cell_skeleton();
  cell["sib"] = {{"type", 2}, {"content", nlohmann::json::object()}};

  auto res = cmd.execute(wrap(cell));
  ASSERT_FALSE(res.has_value());
  EXPECT_NE(res.error().find("string"), std::string::npos) << "actual: " << res.error();
}

// Content-level field validation.

TEST(sib_update_remote_command, sib2_invalid_q_hyst_value_returns_error)
{
  capturing_du_configurator mock;
  sib_update_remote_command cmd{mock};

  auto cell   = make_cell_skeleton();
  cell["sib"] = {{"type", "sib2"},
                 {"content",
                  {{"q_hyst_db", 7}, // 7 is not a valid q_hyst_db value (0-6,8,10,...,24)
                   {"thresh_serving_low_p", 14},
                   {"cell_reselection_priority", 4},
                   {"q_rx_lev_min", -70},
                   {"s_intra_search_p", 31},
                   {"t_reselection_nr", 1}}}};

  auto res = cmd.execute(wrap(cell));
  ASSERT_FALSE(res.has_value());
  EXPECT_NE(res.error().find("q_hyst_db"), std::string::npos) << "actual: " << res.error();
}

TEST(sib_update_remote_command, sib2_q_rx_lev_min_out_of_range_returns_error)
{
  capturing_du_configurator mock;
  sib_update_remote_command cmd{mock};

  auto cell   = make_cell_skeleton();
  cell["sib"] = {{"type", "sib2"},
                 {"content",
                  {{"q_hyst_db", 4},
                   {"thresh_serving_low_p", 14},
                   {"cell_reselection_priority", 4},
                   {"q_rx_lev_min", -100}, // below allowed range [-70, -22]
                   {"s_intra_search_p", 31},
                   {"t_reselection_nr", 1}}}};

  auto res = cmd.execute(wrap(cell));
  ASSERT_FALSE(res.has_value());
  EXPECT_NE(res.error().find("q_rx_lev_min"), std::string::npos) << "actual: " << res.error();
  EXPECT_NE(res.error().find("out of range"), std::string::npos) << "actual: " << res.error();
}

// q_rx_lev_min is bounded [-70, -22] and stored as int8_t. JSON value 200 must
// be rejected even though static_cast<int8_t>(200) = -56 falls inside the bound.
// Guards against narrowing bugs where val.get<int8_t>() would silently wrap.
TEST(sib_update_remote_command, sib2_q_rx_lev_min_positive_overflow_rejected)
{
  capturing_du_configurator mock;
  sib_update_remote_command cmd{mock};

  auto cell   = make_cell_skeleton();
  cell["sib"] = {{"type", "sib2"},
                 {"content",
                  {{"q_hyst_db", 4},
                   {"thresh_serving_low_p", 14},
                   {"cell_reselection_priority", 4},
                   {"q_rx_lev_min", 200}, // above int8_t bound; static_cast wraps to -56
                   {"s_intra_search_p", 31},
                   {"t_reselection_nr", 1}}}};

  auto res = cmd.execute(wrap(cell));
  ASSERT_FALSE(res.has_value());
  EXPECT_NE(res.error().find("q_rx_lev_min"), std::string::npos) << "actual: " << res.error();
  EXPECT_NE(res.error().find("out of range"), std::string::npos) << "actual: " << res.error();
}

// thresh_serving_low_p is bounded [0, 31] and stored as uint8_t. JSON 256 must
// be rejected even though static_cast<uint8_t>(256) = 0 falls inside the bound.
// Guards against narrowing bugs where val.get<uint8_t>() would silently wrap.
TEST(sib_update_remote_command, sib2_thresh_serving_low_p_overshoot_rejected)
{
  capturing_du_configurator mock;
  sib_update_remote_command cmd{mock};

  auto cell   = make_cell_skeleton();
  cell["sib"] = {{"type", "sib2"},
                 {"content",
                  {{"q_hyst_db", 4},
                   {"thresh_serving_low_p", 256}, // above uint8_t bound; static_cast wraps to 0
                   {"cell_reselection_priority", 4},
                   {"q_rx_lev_min", -70},
                   {"s_intra_search_p", 31},
                   {"t_reselection_nr", 1}}}};

  auto res = cmd.execute(wrap(cell));
  ASSERT_FALSE(res.has_value());
  EXPECT_NE(res.error().find("thresh_serving_low_p"), std::string::npos) << "actual: " << res.error();
  EXPECT_NE(res.error().find("out of range"), std::string::npos) << "actual: " << res.error();
}

// Boundary tests for SIB2 bounded_integer fields: exact MIN, exact MAX, just
// outside on each side. Make sure the validation is inclusive on both ends.

TEST(sib_update_remote_command, sib2_q_rx_lev_min_at_min_boundary_accepted)
{
  capturing_du_configurator mock;
  sib_update_remote_command cmd{mock};

  auto cell   = make_cell_skeleton();
  cell["sib"] = {{"type", "sib2"}, {"content", sib2_content_with(-70, 14, 4)}};

  auto res = cmd.execute(wrap(cell));
  ASSERT_TRUE(res.has_value()) << res.error();
}

TEST(sib_update_remote_command, sib2_q_rx_lev_min_at_max_boundary_accepted)
{
  capturing_du_configurator mock;
  sib_update_remote_command cmd{mock};

  auto cell   = make_cell_skeleton();
  cell["sib"] = {{"type", "sib2"}, {"content", sib2_content_with(-22, 14, 4)}};

  auto res = cmd.execute(wrap(cell));
  ASSERT_TRUE(res.has_value()) << res.error();
}

TEST(sib_update_remote_command, sib2_q_rx_lev_min_just_below_min_rejected)
{
  capturing_du_configurator mock;
  sib_update_remote_command cmd{mock};

  auto cell   = make_cell_skeleton();
  cell["sib"] = {{"type", "sib2"}, {"content", sib2_content_with(-71, 14, 4)}};

  auto res = cmd.execute(wrap(cell));
  ASSERT_FALSE(res.has_value());
  EXPECT_NE(res.error().find("q_rx_lev_min"), std::string::npos) << "actual: " << res.error();
}

TEST(sib_update_remote_command, sib2_q_rx_lev_min_just_above_max_rejected)
{
  capturing_du_configurator mock;
  sib_update_remote_command cmd{mock};

  auto cell   = make_cell_skeleton();
  cell["sib"] = {{"type", "sib2"}, {"content", sib2_content_with(-21, 14, 4)}};

  auto res = cmd.execute(wrap(cell));
  ASSERT_FALSE(res.has_value());
  EXPECT_NE(res.error().find("q_rx_lev_min"), std::string::npos) << "actual: " << res.error();
}

TEST(sib_update_remote_command, sib2_thresh_serving_low_p_at_min_boundary_accepted)
{
  capturing_du_configurator mock;
  sib_update_remote_command cmd{mock};

  auto cell   = make_cell_skeleton();
  cell["sib"] = {{"type", "sib2"}, {"content", sib2_content_with(-70, 0, 4)}};

  auto res = cmd.execute(wrap(cell));
  ASSERT_TRUE(res.has_value()) << res.error();
}

TEST(sib_update_remote_command, sib2_thresh_serving_low_p_at_max_boundary_accepted)
{
  capturing_du_configurator mock;
  sib_update_remote_command cmd{mock};

  auto cell   = make_cell_skeleton();
  cell["sib"] = {{"type", "sib2"}, {"content", sib2_content_with(-70, 31, 4)}};

  auto res = cmd.execute(wrap(cell));
  ASSERT_TRUE(res.has_value()) << res.error();
}

TEST(sib_update_remote_command, sib2_thresh_serving_low_p_just_above_max_rejected)
{
  capturing_du_configurator mock;
  sib_update_remote_command cmd{mock};

  auto cell   = make_cell_skeleton();
  cell["sib"] = {{"type", "sib2"}, {"content", sib2_content_with(-70, 32, 4)}};

  auto res = cmd.execute(wrap(cell));
  ASSERT_FALSE(res.has_value());
  EXPECT_NE(res.error().find("thresh_serving_low_p"), std::string::npos) << "actual: " << res.error();
}

TEST(sib_update_remote_command, sib2_cell_reselection_priority_at_max_boundary_accepted)
{
  capturing_du_configurator mock;
  sib_update_remote_command cmd{mock};

  auto cell   = make_cell_skeleton();
  cell["sib"] = {{"type", "sib2"}, {"content", sib2_content_with(-70, 14, 7)}};

  auto res = cmd.execute(wrap(cell));
  ASSERT_TRUE(res.has_value()) << res.error();
}

TEST(sib_update_remote_command, sib2_cell_reselection_priority_just_above_max_rejected)
{
  capturing_du_configurator mock;
  sib_update_remote_command cmd{mock};

  auto cell   = make_cell_skeleton();
  cell["sib"] = {{"type", "sib2"}, {"content", sib2_content_with(-70, 14, 8)}};

  auto res = cmd.execute(wrap(cell));
  ASSERT_FALSE(res.has_value());
  EXPECT_NE(res.error().find("cell_reselection_priority"), std::string::npos) << "actual: " << res.error();
}

TEST(sib_update_remote_command, sib2_missing_mandatory_field_returns_error)
{
  capturing_du_configurator mock;
  sib_update_remote_command cmd{mock};

  auto cell   = make_cell_skeleton();
  cell["sib"] = {{"type", "sib2"},
                 {"content",
                  {// q_hyst_db omitted
                   {"thresh_serving_low_p", 14},
                   {"cell_reselection_priority", 4},
                   {"q_rx_lev_min", -70},
                   {"s_intra_search_p", 31},
                   {"t_reselection_nr", 1}}}};

  auto res = cmd.execute(wrap(cell));
  ASSERT_FALSE(res.has_value());
  EXPECT_NE(res.error().find("q_hyst_db"), std::string::npos) << "actual: " << res.error();
  EXPECT_NE(res.error().find("missing"), std::string::npos) << "actual: " << res.error();
}

TEST(sib_update_remote_command, sib3_pci_out_of_range_returns_error)
{
  capturing_du_configurator mock;
  sib_update_remote_command cmd{mock};

  auto cell   = make_cell_skeleton();
  cell["sib"] = {{"type", "sib3"},
                 {"content",
                  {{"intra_freq_neigh_cell_list",
                    nlohmann::json::array({{{"pci", 2000}, {"q_offset_cell", 0}}})}}}}; // PCI max is 1007

  auto res = cmd.execute(wrap(cell));
  ASSERT_FALSE(res.has_value());
  EXPECT_NE(res.error().find("pci"), std::string::npos) << "actual: " << res.error();
}

TEST(sib_update_remote_command, sib3_invalid_q_offset_cell_value_returns_error)
{
  capturing_du_configurator mock;
  sib_update_remote_command cmd{mock};

  auto cell   = make_cell_skeleton();
  cell["sib"] = {{"type", "sib3"},
                 {"content",
                  {{"intra_freq_neigh_cell_list",
                    nlohmann::json::array({{{"pci", 47}, {"q_offset_cell", 7}}})}}}}; // 7 invalid; valid ±(1..6,8..24)

  auto res = cmd.execute(wrap(cell));
  ASSERT_FALSE(res.has_value());
  EXPECT_NE(res.error().find("q_offset_cell"), std::string::npos) << "actual: " << res.error();
}

// Narrowing-wrap regression tests for the enum-mapped helpers (parse_q_hyst_db,
// parse_q_offset_range, parse_sib3 range parsing). With get<int> / get<unsigned>
// the JSON value would static_cast onto a 32-bit type and could land on a valid
// switch case; reading into int64_t preserves the original value so the switch
// default catches it.

TEST(sib_update_remote_command, sib2_q_hyst_db_wrap_to_valid_case_rejected)
{
  capturing_du_configurator mock;
  sib_update_remote_command cmd{mock};

  auto cell = make_cell_skeleton();
  // 2^32 = 4294967296: get<int> would static_cast to 0 (a valid q_hyst_db case);
  // get<int64_t> preserves the value so the switch falls through to default.
  cell["sib"] = {{"type", "sib2"},
                 {"content",
                  {{"q_hyst_db", 4294967296LL},
                   {"thresh_serving_low_p", 14},
                   {"cell_reselection_priority", 4},
                   {"q_rx_lev_min", -70},
                   {"s_intra_search_p", 31},
                   {"t_reselection_nr", 1}}}};

  auto res = cmd.execute(wrap(cell));
  ASSERT_FALSE(res.has_value());
  EXPECT_NE(res.error().find("q_hyst_db"), std::string::npos) << "actual: " << res.error();
  EXPECT_NE(res.error().find("invalid"), std::string::npos) << "actual: " << res.error();
}

TEST(sib_update_remote_command, sib3_q_offset_cell_wrap_to_valid_case_rejected)
{
  capturing_du_configurator mock;
  sib_update_remote_command cmd{mock};

  auto cell = make_cell_skeleton();
  // 2^32 = 4294967296: get<int> would static_cast to 0 (a valid q_offset_range case);
  // get<int64_t> preserves the value so the switch falls through to default.
  cell["sib"] = {
      {"type", "sib3"},
      {"content",
       {{"intra_freq_neigh_cell_list", nlohmann::json::array({{{"pci", 47}, {"q_offset_cell", 4294967296LL}}})}}}};

  auto res = cmd.execute(wrap(cell));
  ASSERT_FALSE(res.has_value());
  EXPECT_NE(res.error().find("q_offset_cell"), std::string::npos) << "actual: " << res.error();
}

TEST(sib_update_remote_command, sib3_excluded_range_wrap_to_valid_case_rejected)
{
  capturing_du_configurator mock;
  sib_update_remote_command cmd{mock};

  auto cell = make_cell_skeleton();
  // 2^32 + 1 = 4294967297: get<unsigned> would static_cast to 1 (a valid pci_range case);
  // get<int64_t> preserves the value so the switch falls through to default.
  cell["sib"] = {
      {"type", "sib3"},
      {"content",
       {{"intra_freq_excluded_cell_list", nlohmann::json::array({{{"pci_start", 100}, {"range", 4294967297LL}}})}}}};

  auto res = cmd.execute(wrap(cell));
  ASSERT_FALSE(res.has_value());
  EXPECT_NE(res.error().find("range"), std::string::npos) << "actual: " << res.error();
}

TEST(sib_update_remote_command, sib4_arfcn_out_of_range_returns_error)
{
  // Above the 3GPP NR-ARFCN max of 3279165; without a range check, uint32_t truncation would
  // silently accept a bogus value.
  capturing_du_configurator mock;
  sib_update_remote_command cmd{mock};

  auto cell   = make_cell_skeleton();
  cell["sib"] = {{"type", "sib4"},
                 {"content",
                  {{"inter_freq_carrier_freq_list",
                    nlohmann::json::array({{{"arfcn", 5000000000ULL},
                                            {"ssb_scs", 30},
                                            {"derive_ssb_index_from_cell", true},
                                            {"q_rx_lev_min", -70},
                                            {"thresh_x_high_p", 16},
                                            {"thresh_x_low_p", 4}}})}}}};

  auto res = cmd.execute(wrap(cell));
  ASSERT_FALSE(res.has_value());
  EXPECT_NE(res.error().find("arfcn"), std::string::npos) << "actual: " << res.error();
  EXPECT_NE(res.error().find("range"), std::string::npos) << "actual: " << res.error();
}

TEST(sib_update_remote_command, sib4_invalid_scs_value_returns_error)
{
  capturing_du_configurator mock;
  sib_update_remote_command cmd{mock};

  auto cell   = make_cell_skeleton();
  cell["sib"] = {{"type", "sib4"},
                 {"content",
                  {{"inter_freq_carrier_freq_list",
                    nlohmann::json::array({{{"arfcn", 649632},
                                            {"ssb_scs", 45}, // not a valid kHz value
                                            {"derive_ssb_index_from_cell", true},
                                            {"q_rx_lev_min", -70},
                                            {"thresh_x_high_p", 16},
                                            {"thresh_x_low_p", 4}}})}}}};

  auto res = cmd.execute(wrap(cell));
  ASSERT_FALSE(res.has_value());
  EXPECT_NE(res.error().find("ssb_scs"), std::string::npos) << "actual: " << res.error();
}

TEST(sib_update_remote_command, sib3_with_empty_content_is_valid)
{
  // SIB3 has no mandatory top-level fields; an update with empty content should produce
  // a sib3_info with empty neighbor lists (a clear-all semantic).
  capturing_du_configurator mock;
  sib_update_remote_command cmd{mock};

  auto cell   = make_cell_skeleton();
  cell["sib"] = {{"type", "sib3"}, {"content", nlohmann::json::object()}};

  auto res = cmd.execute(wrap(cell));
  ASSERT_TRUE(res.has_value()) << res.error();

  const auto& sib3 = std::get<sib3_info>(*mock.last_req->cells[0].new_sys_info);
  EXPECT_TRUE(sib3.intra_freq_neigh_cell_list.empty());
  EXPECT_TRUE(sib3.intra_freq_excluded_cell_list.empty());
}

// SIB3/SIB4 list cardinality boundary tests. The RRC ASN.1 encoder caps intra_freq_neigh_cell_list and
// intra_freq_excluded_cell_list at MAX_NOF_SIB3_INTRA_FREQ_CELLS entries each, and inter_freq_carrier_freq_list at
// MAX_NOF_SIB4_INTER_FREQ_CARRIERS entries; an oversized list must be rejected here, at the parser boundary, rather
// than reaching the encoder.

TEST(sib_update_remote_command, sib3_neigh_cell_list_at_max_boundary_accepted)
{
  capturing_du_configurator mock;
  sib_update_remote_command cmd{mock};

  auto cell   = make_cell_skeleton();
  cell["sib"] = {{"type", "sib3"},
                 {"content", {{"intra_freq_neigh_cell_list", make_neigh_cell_list(MAX_NOF_SIB3_INTRA_FREQ_CELLS)}}}};

  auto res = cmd.execute(wrap(cell));
  ASSERT_TRUE(res.has_value()) << res.error();

  const auto& sib3 = std::get<sib3_info>(*mock.last_req->cells[0].new_sys_info);
  EXPECT_EQ(sib3.intra_freq_neigh_cell_list.size(), MAX_NOF_SIB3_INTRA_FREQ_CELLS);
}

TEST(sib_update_remote_command, sib3_neigh_cell_list_exceeding_max_rejected)
{
  capturing_du_configurator mock;
  sib_update_remote_command cmd{mock};

  auto cell   = make_cell_skeleton();
  cell["sib"] = {
      {"type", "sib3"},
      {"content", {{"intra_freq_neigh_cell_list", make_neigh_cell_list(MAX_NOF_SIB3_INTRA_FREQ_CELLS + 1)}}}};

  auto res = cmd.execute(wrap(cell));
  ASSERT_FALSE(res.has_value());
  EXPECT_NE(res.error().find("intra_freq_neigh_cell_list"), std::string::npos) << "actual: " << res.error();
  EXPECT_FALSE(mock.last_req.has_value());
}

TEST(sib_update_remote_command, sib3_excluded_cell_list_at_max_boundary_accepted)
{
  capturing_du_configurator mock;
  sib_update_remote_command cmd{mock};

  auto cell   = make_cell_skeleton();
  cell["sib"] = {
      {"type", "sib3"},
      {"content", {{"intra_freq_excluded_cell_list", make_excluded_cell_list(MAX_NOF_SIB3_INTRA_FREQ_CELLS)}}}};

  auto res = cmd.execute(wrap(cell));
  ASSERT_TRUE(res.has_value()) << res.error();

  const auto& sib3 = std::get<sib3_info>(*mock.last_req->cells[0].new_sys_info);
  EXPECT_EQ(sib3.intra_freq_excluded_cell_list.size(), MAX_NOF_SIB3_INTRA_FREQ_CELLS);
}

TEST(sib_update_remote_command, sib3_excluded_cell_list_exceeding_max_rejected)
{
  capturing_du_configurator mock;
  sib_update_remote_command cmd{mock};

  auto cell   = make_cell_skeleton();
  cell["sib"] = {
      {"type", "sib3"},
      {"content", {{"intra_freq_excluded_cell_list", make_excluded_cell_list(MAX_NOF_SIB3_INTRA_FREQ_CELLS + 1)}}}};

  auto res = cmd.execute(wrap(cell));
  ASSERT_FALSE(res.has_value());
  EXPECT_NE(res.error().find("intra_freq_excluded_cell_list"), std::string::npos) << "actual: " << res.error();
  EXPECT_FALSE(mock.last_req.has_value());
}

TEST(sib_update_remote_command, sib4_carrier_freq_list_at_max_boundary_accepted)
{
  capturing_du_configurator mock;
  sib_update_remote_command cmd{mock};

  auto cell   = make_cell_skeleton();
  cell["sib"] = {{"type", "sib4"},
                 {"content", {{"inter_freq_carrier_freq_list", make_carrier_list(MAX_NOF_SIB4_INTER_FREQ_CARRIERS)}}}};

  auto res = cmd.execute(wrap(cell));
  ASSERT_TRUE(res.has_value()) << res.error();

  const auto& sib4 = std::get<sib4_info>(*mock.last_req->cells[0].new_sys_info);
  EXPECT_EQ(sib4.inter_freq_carrier_freq_list.size(), MAX_NOF_SIB4_INTER_FREQ_CARRIERS);
}

TEST(sib_update_remote_command, sib4_carrier_freq_list_exceeding_max_rejected)
{
  capturing_du_configurator mock;
  sib_update_remote_command cmd{mock};

  auto cell   = make_cell_skeleton();
  cell["sib"] = {
      {"type", "sib4"},
      {"content", {{"inter_freq_carrier_freq_list", make_carrier_list(MAX_NOF_SIB4_INTER_FREQ_CARRIERS + 1)}}}};

  auto res = cmd.execute(wrap(cell));
  ASSERT_FALSE(res.has_value());
  EXPECT_NE(res.error().find("inter_freq_carrier_freq_list"), std::string::npos) << "actual: " << res.error();
  EXPECT_FALSE(mock.last_req.has_value());
}

// Multi-cell.

TEST(sib_update_remote_command, multi_cell_request_produces_multiple_cell_entries)
{
  capturing_du_configurator mock;
  sib_update_remote_command cmd{mock};

  nlohmann::json cell_a = make_cell_skeleton();
  cell_a["sib"]         = {
      {"type", "sib3"},
      {"content", {{"intra_freq_neigh_cell_list", nlohmann::json::array({{{"pci", 47}, {"q_offset_cell", 0}}})}}}};

  nlohmann::json cell_b;
  cell_b["plmn"] = "001001";
  cell_b["nci"]  = uint64_t{6733825};
  cell_b["sib"]  = {
      {"type", "sib3"},
      {"content", {{"intra_freq_neigh_cell_list", nlohmann::json::array({{{"pci", 48}, {"q_offset_cell", 2}}})}}}};

  nlohmann::json req;
  req["cells"] = nlohmann::json::array({cell_a, cell_b});

  auto res = cmd.execute(req);
  ASSERT_TRUE(res.has_value()) << res.error();

  ASSERT_TRUE(mock.last_req.has_value());
  ASSERT_EQ(mock.last_req->cells.size(), 2U);
  EXPECT_EQ(std::get<sib3_info>(*mock.last_req->cells[0].new_sys_info).intra_freq_neigh_cell_list[0].pci, 47);
  EXPECT_EQ(std::get<sib3_info>(*mock.last_req->cells[1].new_sys_info).intra_freq_neigh_cell_list[0].pci, 48);
}

// Downstream failure propagation.

TEST(sib_update_remote_command, configurator_failure_is_reported_as_error)
{
  capturing_du_configurator mock;
  mock.next_response_success = false; // simulate DU rejecting the config
  sib_update_remote_command cmd{mock};

  auto cell   = make_cell_skeleton();
  cell["sib"] = {{"type", "sib3"}, {"content", nlohmann::json::object()}};

  auto res = cmd.execute(wrap(cell));
  ASSERT_FALSE(res.has_value());
  EXPECT_NE(res.error().find("failed"), std::string::npos) << "actual: " << res.error();
}

// --- rrm_policy_ratio_set: integer range validation ---
// The parser must reject out-of-range integers instead of silently narrowing them
// (get<uint8_t>/get<uint32_t>/get<int>), which would truncate a crafted value into an in-range one and select the wrong
// slice or PRB ratio.

namespace {

/// Builds a minimal valid rrm_policy_ratio_set request with a single policy member.
nlohmann::json make_rrm_request(nlohmann::json member)
{
  nlohmann::json req;
  req["policies"]["resourceType"]        = "PRB";
  req["policies"]["rRMPolicyMemberList"] = nlohmann::json::array({std::move(member)});
  return req;
}

} // namespace

TEST(rrm_policy_ratio_set_remote_command, valid_request_is_accepted)
{
  capturing_du_configurator       mock;
  rrm_policy_ratio_remote_command cmd{mock};

  auto req                                = make_rrm_request({{"plmn", "001001"}, {"sst", 1}, {"sd", 1}});
  req["policies"]["min_prb_policy_ratio"] = 10;
  req["policies"]["max_prb_policy_ratio"] = 90;
  req["policies"]["dedicated_ratio"]      = 50;

  auto res = cmd.execute(req);
  ASSERT_TRUE(res.has_value()) << res.error();
  EXPECT_TRUE(mock.last_req.has_value());
}

TEST(rrm_policy_ratio_set_remote_command, rejects_out_of_range_sst)
{
  capturing_du_configurator       mock;
  rrm_policy_ratio_remote_command cmd{mock};

  // 256 does not fit in the 8-bit SST; get<uint8_t>() would truncate it to 0 and select a different slice.
  auto res = cmd.execute(make_rrm_request({{"plmn", "001001"}, {"sst", 256}}));
  ASSERT_FALSE(res.has_value());
  EXPECT_NE(res.error().find("sst"), std::string::npos) << "actual: " << res.error();
  EXPECT_FALSE(mock.last_req.has_value());
}

TEST(rrm_policy_ratio_set_remote_command, rejects_out_of_range_sd)
{
  capturing_du_configurator       mock;
  rrm_policy_ratio_remote_command cmd{mock};

  // 2^32 + 5 does not fit in uint32; get<uint32_t>() would truncate it to 5, which create() would then accept as valid.
  auto res = cmd.execute(make_rrm_request({{"plmn", "001001"}, {"sst", 1}, {"sd", 4294967301LL}}));
  ASSERT_FALSE(res.has_value());
  EXPECT_NE(res.error().find("sd"), std::string::npos) << "actual: " << res.error();
}

TEST(rrm_policy_ratio_set_remote_command, rejects_prb_ratio_that_would_truncate_into_range)
{
  capturing_du_configurator       mock;
  rrm_policy_ratio_remote_command cmd{mock};

  // 2^32 + 50 truncates to 50 via get<int>(), which would slip past the 0..100 check on the narrowed value.
  auto req                                = make_rrm_request({{"plmn", "001001"}, {"sst", 1}});
  req["policies"]["min_prb_policy_ratio"] = 4294967346LL;

  auto res = cmd.execute(req);
  ASSERT_FALSE(res.has_value());
  EXPECT_NE(res.error().find("min_prb_policy_ratio"), std::string::npos) << "actual: " << res.error();
}

// --- ssb_set: integer range validation ---

TEST(ssb_set_remote_command, valid_request_is_accepted)
{
  capturing_du_configurator mock;
  ssb_modify_remote_command cmd{mock};

  auto cell                   = make_cell_skeleton();
  cell["ssb_block_power_dbm"] = 10;

  auto res = cmd.execute(wrap(cell));
  ASSERT_TRUE(res.has_value()) << res.error();
  EXPECT_TRUE(mock.last_req.has_value());
}

TEST(ssb_set_remote_command, rejects_ssb_power_that_would_truncate_into_range)
{
  capturing_du_configurator mock;
  ssb_modify_remote_command cmd{mock};

  // 2^32 + 25 truncates to 25 via get<int>(), which would slip past the -60..50 check on the narrowed value.
  auto cell                   = make_cell_skeleton();
  cell["ssb_block_power_dbm"] = 4294967321LL;

  auto res = cmd.execute(wrap(cell));
  ASSERT_FALSE(res.has_value());
  EXPECT_NE(res.error().find("ssb_block_power_dbm"), std::string::npos) << "actual: " << res.error();
}

TEST(ssb_set_remote_command, rejects_uint64_max_ssb_power)
{
  capturing_du_configurator mock;
  ssb_modify_remote_command cmd{mock};

  // UINT64_MAX is stored as an unsigned JSON integer; reading it as int64 wraps to -1, which sits inside the valid
  // -60..50 window. The signed/unsigned-aware parse must reject it (this is the field whose range includes negatives).
  auto cell                   = make_cell_skeleton();
  cell["ssb_block_power_dbm"] = std::numeric_limits<uint64_t>::max();

  auto res = cmd.execute(wrap(cell));
  ASSERT_FALSE(res.has_value());
  EXPECT_NE(res.error().find("ssb_block_power_dbm"), std::string::npos) << "actual: " << res.error();
}

// The three PRB-ratio fields share the same parse; exercise them all so a future edit to one path is caught. Every
// field must reject out-of-range values (including a uint64 that would wrap) and accept the boundaries.
TEST(rrm_policy_ratio_set_remote_command, prb_ratio_range_is_enforced_for_every_field)
{
  for (const char* field : {"min_prb_policy_ratio", "max_prb_policy_ratio", "dedicated_ratio"}) {
    for (const nlohmann::json& bad :
         {nlohmann::json(-1), nlohmann::json(101), nlohmann::json(std::numeric_limits<uint64_t>::max())}) {
      capturing_du_configurator       mock;
      rrm_policy_ratio_remote_command cmd{mock};
      auto                            req = make_rrm_request({{"plmn", "001001"}, {"sst", 1}});
      req["policies"][field]              = bad;
      auto res                            = cmd.execute(req);
      ASSERT_FALSE(res.has_value()) << field << " should reject " << bad.dump();
      EXPECT_NE(res.error().find(field), std::string::npos) << "actual: " << res.error();
    }
    for (int good : {0, 100}) {
      capturing_du_configurator       mock;
      rrm_policy_ratio_remote_command cmd{mock};
      auto                            req = make_rrm_request({{"plmn", "001001"}, {"sst", 1}});
      req["policies"][field]              = good;
      auto res                            = cmd.execute(req);
      ASSERT_TRUE(res.has_value()) << field << "=" << good << ": " << res.error();
    }
  }
}

TEST(rrm_policy_ratio_set_remote_command, rejects_uint64_max_sst_and_sd)
{
  {
    capturing_du_configurator       mock;
    rrm_policy_ratio_remote_command cmd{mock};
    auto res = cmd.execute(make_rrm_request({{"plmn", "001001"}, {"sst", std::numeric_limits<uint64_t>::max()}}));
    ASSERT_FALSE(res.has_value());
    EXPECT_NE(res.error().find("sst"), std::string::npos) << "actual: " << res.error();
  }
  {
    capturing_du_configurator       mock;
    rrm_policy_ratio_remote_command cmd{mock};
    auto                            res =
        cmd.execute(make_rrm_request({{"plmn", "001001"}, {"sst", 1}, {"sd", std::numeric_limits<uint64_t>::max()}}));
    ASSERT_FALSE(res.has_value());
    EXPECT_NE(res.error().find("sd"), std::string::npos) << "actual: " << res.error();
  }
}

TEST(sib_update_remote_command, rejects_uint64_that_wraps_into_q_rx_lev_min_range)
{
  capturing_du_configurator mock;
  sib_update_remote_command cmd{mock};

  // q_rx_lev_min is [-70, -22]. 2^64 - 22 read as int64 wraps to -22, a valid boundary; it must be rejected.
  auto cell   = make_cell_skeleton();
  cell["sib"] = {{"type", "sib2"},
                 {"content",
                  {{"q_hyst_db", 4},
                   {"thresh_serving_low_p", 14},
                   {"cell_reselection_priority", 4},
                   {"q_rx_lev_min", 18446744073709551594ULL},
                   {"s_intra_search_p", 31},
                   {"t_reselection_nr", 1}}}};

  auto res = cmd.execute(wrap(cell));
  ASSERT_FALSE(res.has_value());
  EXPECT_NE(res.error().find("q_rx_lev_min"), std::string::npos) << "actual: " << res.error();
}

TEST(sib_update_remote_command, rejects_uint64_that_wraps_into_q_offset_cell)
{
  capturing_du_configurator mock;
  sib_update_remote_command cmd{mock};

  // q_offset_cell accepts negative dB offsets; UINT64_MAX read as int64 wraps to -1, a valid offset. Reject it.
  auto cell   = make_cell_skeleton();
  cell["sib"] = {{"type", "sib3"},
                 {"content",
                  {{"intra_freq_neigh_cell_list",
                    nlohmann::json::array({{{"pci", 47}, {"q_offset_cell", std::numeric_limits<uint64_t>::max()}}})}}}};

  auto res = cmd.execute(wrap(cell));
  ASSERT_FALSE(res.has_value());
  EXPECT_NE(res.error().find("q_offset_cell"), std::string::npos) << "actual: " << res.error();
}

TEST(sib_update_remote_command, rejects_uint64_that_wraps_into_q_offset_freq)
{
  capturing_du_configurator mock;
  sib_update_remote_command cmd{mock};

  auto cell   = make_cell_skeleton();
  cell["sib"] = {{"type", "sib4"},
                 {"content",
                  {{"inter_freq_carrier_freq_list",
                    nlohmann::json::array({{{"arfcn", 649632},
                                            {"ssb_scs", 30},
                                            {"derive_ssb_index_from_cell", true},
                                            {"q_rx_lev_min", -70},
                                            {"thresh_x_high_p", 16},
                                            {"thresh_x_low_p", 4},
                                            {"q_offset_freq", std::numeric_limits<uint64_t>::max()}}})}}}};

  auto res = cmd.execute(wrap(cell));
  ASSERT_FALSE(res.has_value());
  EXPECT_NE(res.error().find("q_offset_freq"), std::string::npos) << "actual: " << res.error();
}

// Every remote-command integer routes through the same "reject a uint64 above INT64_MAX" guard. This drives
// UINT64_MAX through each guarded SIB field individually so a future field added without the guard is caught here,
// even though a static read shows every current path already has it (table-driven regression net).
TEST(sib_update_remote_command, uint64_max_is_rejected_for_every_guarded_field)
{
  const uint64_t big = std::numeric_limits<uint64_t>::max();

  auto expect_rejected = [](nlohmann::json cell, const std::string& what) {
    capturing_du_configurator mock;
    sib_update_remote_command cmd{mock};
    auto                      res = cmd.execute(wrap(std::move(cell)));
    EXPECT_FALSE(res.has_value()) << what << " with UINT64_MAX was accepted";
    EXPECT_FALSE(mock.last_req.has_value()) << what << " reached the DU despite UINT64_MAX";
  };

  // SIB2 bounded/enum fields (q_hyst, the reselection thresholds/priority, q_rx_lev_min, t_reselection).
  for (const char* field : {"q_hyst_db",
                            "thresh_serving_low_p",
                            "cell_reselection_priority",
                            "q_rx_lev_min",
                            "s_intra_search_p",
                            "t_reselection_nr"}) {
    auto content   = sib2_content_with(-70, 14, 4);
    content[field] = big;
    auto cell      = make_cell_skeleton();
    cell["sib"]    = {{"type", "sib2"}, {"content", content}};
    expect_rejected(std::move(cell), std::string{"sib2."} + field);
  }

  // SIB3: PCI + q_offset_cell in the neighbour list, PCI-start + excluded range in the excluded list.
  const auto sib3_base = [] {
    return nlohmann::json{
        {"intra_freq_neigh_cell_list", nlohmann::json::array({{{"pci", 47}, {"q_offset_cell", 0}}})},
        {"intra_freq_excluded_cell_list", nlohmann::json::array({{{"pci_start", 100}, {"range", 4}}})}};
  };
  for (const char* field : {"pci", "q_offset_cell"}) {
    auto content                                    = sib3_base();
    content["intra_freq_neigh_cell_list"][0][field] = big;
    auto cell                                       = make_cell_skeleton();
    cell["sib"]                                     = {{"type", "sib3"}, {"content", content}};
    expect_rejected(std::move(cell), std::string{"sib3.neigh."} + field);
  }
  for (const char* field : {"pci_start", "range"}) {
    auto content                                       = sib3_base();
    content["intra_freq_excluded_cell_list"][0][field] = big;
    auto cell                                          = make_cell_skeleton();
    cell["sib"]                                        = {{"type", "sib3"}, {"content", content}};
    expect_rejected(std::move(cell), std::string{"sib3.excluded."} + field);
  }

  // SIB4 carrier fields (NR-ARFCN, SSB SCS, the bounded thresholds/q_rx_lev_min, q_offset_freq).
  const auto sib4_base = [] {
    return nlohmann::json{{"inter_freq_carrier_freq_list",
                           nlohmann::json::array({{{"arfcn", 649632},
                                                   {"ssb_scs", 30},
                                                   {"derive_ssb_index_from_cell", true},
                                                   {"q_rx_lev_min", -70},
                                                   {"thresh_x_high_p", 16},
                                                   {"thresh_x_low_p", 4},
                                                   {"q_offset_freq", 0}}})}};
  };
  for (const char* field : {"arfcn", "ssb_scs", "q_rx_lev_min", "thresh_x_high_p", "thresh_x_low_p", "q_offset_freq"}) {
    auto content                                      = sib4_base();
    content["inter_freq_carrier_freq_list"][0][field] = big;
    auto cell                                         = make_cell_skeleton();
    cell["sib"]                                       = {{"type", "sib4"}, {"content", content}};
    expect_rejected(std::move(cell), std::string{"sib4."} + field);
  }
}

TEST(ue_sched_config_remote_command, valid_request_builds_ue_config)
{
  capturing_du_configurator      configurator;
  ue_sched_config_remote_command cmd(configurator);

  nlohmann::json req = {{"ue_index", 3},
                        {"plmn", "00101"},
                        {"sst", 1},
                        {"sd", 5},
                        {"min_prb_policy_ratio", 10},
                        {"max_prb_policy_ratio", 60},
                        {"max_harq_retx", 2}};
  ASSERT_TRUE(cmd.execute(req).has_value());
  ASSERT_TRUE(configurator.last_ue_req.has_value());
  const auto& ue_req = *configurator.last_ue_req;
  EXPECT_EQ(ue_req.ue_id, int_to_gnb_du_ue_f1ap_id(3));
  EXPECT_EQ(ue_req.num_harq_retransmissions, 2U);
  ASSERT_EQ(ue_req.rrm_policy_ratio_list.size(), 1U);
  const auto& group = ue_req.rrm_policy_ratio_list[0];
  EXPECT_EQ(group.minimum_ratio, 10U);
  EXPECT_EQ(group.maximum_ratio, 60U);
  ASSERT_EQ(group.policy_members_list.size(), 1U);
  EXPECT_EQ(group.policy_members_list[0].s_nssai.sst, slice_service_type{1});
  EXPECT_EQ(group.policy_members_list[0].s_nssai.sd, slice_differentiator::create(5).value());
}

TEST(ue_sched_config_remote_command, invalid_requests_are_rejected)
{
  capturing_du_configurator      configurator;
  ue_sched_config_remote_command cmd(configurator);

  const nlohmann::json base = {{"ue_index", 0}, {"plmn", "00101"}, {"sst", 1}};
  ASSERT_TRUE(cmd.execute(base).has_value());

  auto without_ue = base;
  without_ue.erase("ue_index");
  EXPECT_FALSE(cmd.execute(without_ue).has_value());

  auto ue_out_of_range        = base;
  ue_out_of_range["ue_index"] = MAX_NOF_DU_UES;
  EXPECT_FALSE(cmd.execute(ue_out_of_range).has_value());

  auto inverted                    = base;
  inverted["min_prb_policy_ratio"] = 80;
  inverted["max_prb_policy_ratio"] = 20;
  EXPECT_FALSE(cmd.execute(inverted).has_value());

  auto too_many_retx             = base;
  too_many_retx["max_harq_retx"] = 5;
  EXPECT_FALSE(cmd.execute(too_many_retx).has_value());

  auto bad_ratio                    = base;
  bad_ratio["max_prb_policy_ratio"] = 101;
  EXPECT_FALSE(cmd.execute(bad_ratio).has_value());
}

TEST(ue_sched_config_remote_command, du_rejection_is_reported)
{
  capturing_du_configurator configurator;
  configurator.next_ue_response = {false, false, false};
  ue_sched_config_remote_command cmd(configurator);

  EXPECT_FALSE(cmd.execute(nlohmann::json{{"ue_index", 1}, {"plmn", "00101"}, {"sst", 1}}).has_value());
}

// ---- agent_policy_set / la_policy (agentic T1 hook) ----

namespace {

/// Distinct PCIs per test: the policy store is process-wide.
constexpr pci_t la_test_pci_active = 901;
constexpr pci_t la_test_pci_shadow = 902;
constexpr pci_t la_test_pci_red    = 903;

nlohmann::json la_request(pci_t pci, const char* mode)
{
  return {{"layer", "la"}, {"pci", pci}, {"mode", mode}};
}

} // namespace

TEST(agent_policy_remote_command, active_policy_clamps_and_backs_off)
{
  agent_policy_remote_command cmd;
  auto                        req = la_request(la_test_pci_active, "active");
  req["dl_mcs_max"]               = 20;
  req["ul_mcs_backoff"]           = 3;
  auto res                        = cmd.execute(req);
  ASSERT_TRUE(res.has_value());

  la_policy::store& store = la_policy::store::instance();
  EXPECT_EQ(store.apply_dl(la_test_pci_active, sch_mcs_index{27}), sch_mcs_index{20});
  EXPECT_EQ(store.apply_dl(la_test_pci_active, sch_mcs_index{12}), sch_mcs_index{12});
  EXPECT_EQ(store.apply_ul(la_test_pci_active, sch_mcs_index{15}), sch_mcs_index{12});
  EXPECT_EQ(store.apply_ul(la_test_pci_active, sch_mcs_index{2}), sch_mcs_index{0});
  // Cells without a policy are untouched.
  EXPECT_EQ(store.apply_dl(1, sch_mcs_index{27}), sch_mcs_index{27});

  const la_policy::cell_status st = store.status(la_test_pci_active);
  EXPECT_EQ(st.md, la_policy::mode::active);
  EXPECT_EQ(st.version, (*res)["version"].get<uint16_t>());
}

TEST(agent_policy_remote_command, shadow_policy_never_changes_the_mcs)
{
  agent_policy_remote_command cmd;
  auto                        req = la_request(la_test_pci_shadow, "shadow");
  req["dl_mcs_max"]               = 10;
  ASSERT_TRUE(cmd.execute(req).has_value());

  la_policy::store& store = la_policy::store::instance();
  EXPECT_EQ(store.apply_dl(la_test_pci_shadow, sch_mcs_index{25}), sch_mcs_index{25});
  EXPECT_EQ(store.apply_dl(la_test_pci_shadow, sch_mcs_index{5}), sch_mcs_index{5});
  EXPECT_EQ(store.status(la_test_pci_shadow).shadow_diffs, 1U);
}

TEST(agent_policy_remote_command, red_line_disarms_the_policy)
{
  agent_policy_remote_command cmd;
  auto                        req = la_request(la_test_pci_red, "active");
  req["dl_mcs_max"]               = 15;
  req["red_line_bler"]            = 0.2;
  ASSERT_TRUE(cmd.execute(req).has_value());
  const uint16_t version = la_policy::store::instance().status(la_test_pci_red).version;

  la_policy::store& store = la_policy::store::instance();
  for (unsigned i = 0; i != la_policy::red_line_window_tbs; ++i) {
    store.on_feedback(la_test_pci_red, i % 2 == 0); // 50 % BLER
  }
  const la_policy::cell_status st = store.status(la_test_pci_red);
  EXPECT_EQ(st.md, la_policy::mode::off);
  EXPECT_TRUE(st.reverted);
  EXPECT_EQ(st.version, version);
  EXPECT_EQ(store.apply_dl(la_test_pci_red, sch_mcs_index{27}), sch_mcs_index{27});

  // A healthy window does not disarm a fresh policy.
  ASSERT_TRUE(cmd.execute(req).has_value());
  for (unsigned i = 0; i != la_policy::red_line_window_tbs; ++i) {
    store.on_feedback(la_test_pci_red, i % 10 != 0); // 10 % BLER
  }
  EXPECT_EQ(store.status(la_test_pci_red).md, la_policy::mode::active);
  EXPECT_FALSE(store.status(la_test_pci_red).reverted);
}

TEST(agent_policy_remote_command, reset_turns_every_policy_off)
{
  agent_policy_remote_command cmd;
  ASSERT_TRUE(cmd.execute(la_request(904, "active")).has_value());
  auto res = cmd.execute(nlohmann::json{{"layer", "la"}, {"reset", true}});
  ASSERT_TRUE(res.has_value());
  EXPECT_GE((*res)["reset"].get<unsigned>(), 1U);
  EXPECT_EQ(la_policy::store::instance().status(904).md, la_policy::mode::off);
  EXPECT_EQ(la_policy::store::instance().status(la_test_pci_active).md, la_policy::mode::off);
}

TEST(agent_policy_remote_command, invalid_requests_are_rejected)
{
  agent_policy_remote_command cmd;
  EXPECT_FALSE(cmd.execute(nlohmann::json{{"layer", "mac"}, {"pci", 1}, {"mode", "off"}}).has_value());
  EXPECT_FALSE(cmd.execute(nlohmann::json{{"layer", "la"}, {"mode", "off"}}).has_value());
  EXPECT_FALSE(cmd.execute(la_request(1008, "off")).has_value());
  EXPECT_FALSE(cmd.execute(la_request(1, "turbo")).has_value());

  auto big_mcs          = la_request(1, "active");
  big_mcs["dl_mcs_max"] = 32;
  EXPECT_FALSE(cmd.execute(big_mcs).has_value());

  auto big_backoff              = la_request(1, "active");
  big_backoff["ul_mcs_backoff"] = 16;
  EXPECT_FALSE(cmd.execute(big_backoff).has_value());

  auto inverted          = la_request(1, "active");
  inverted["dl_mcs_min"] = 20;
  inverted["dl_mcs_max"] = 10;
  EXPECT_FALSE(cmd.execute(inverted).has_value());

  auto bad_red             = la_request(1, "active");
  bad_red["red_line_bler"] = 0;
  EXPECT_FALSE(cmd.execute(bad_red).has_value());
}
