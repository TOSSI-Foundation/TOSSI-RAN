// SPDX-FileCopyrightText: Copyright (C) 2021-2026 Software Radio Systems Limited
// SPDX-License-Identifier: BSD-3-Clause-Open-MPI
// Portions of this file may implement 3GPP specifications, which may be subject to additional licensing requirements.

/// \file
/// \brief Prints the one-way F1 transport delay of every satellite-hosted gNB-DU, propagated with the same orbital
/// compute module and the same ntn.satellites configuration as the DU itself.
///
/// The F1 of a gNB-DU on board a satellite runs over the satellite radio interface (TR 38.821, Section 5.2.2). A
/// satellite whose gateway is out of view reaches the ground over an inter-satellite link to a neighbour that has one
/// in view (TR 38.821, Section 8.4): a transport-layer reroute, transparent to F1AP. Each period every satellite takes
/// its own feeder link when its gateway sees it above --min_gw_elevation, otherwise the ISL neighbour (--isl) with the
/// shortest feeder + ISL path, otherwise none. scripts/ntn_f1_netem.sh turns each line into a netem setting on that
/// DU's F1 veth.
///
/// Output, one line per satellite per period:
///   <unix_ms> <satellite_idx> <f1_one_way_us> <feeder_one_way_us> <isl_one_way_us> <via_satellite_idx>
/// where via is the satellite whose feeder link carries the F1 (the satellite itself when direct). A satellite with
/// no path prints f1 -1 and via -1.

#include "apps/helpers/ntn/ntn_config_cli11_schema.h"
#include "apps/helpers/ntn/ntn_config_translators.h"
#include "apps/helpers/ntn/ntn_satellite_config.h"
#include "lib/ntn/ntn_orbital_compute_module.h"
#include "ocudu/support/cli11_utils.h"
#include "ocudu/support/config_parsers.h"
#include <cmath>
#include <cstdio>
#include <map>
#include <thread>

using namespace ocudu;
using namespace ocudu_ntn;
using time_point = std::chrono::system_clock::time_point;

/// Speed of light in vacuum [m/s].
static constexpr double SPEED_OF_LIGHT_M_S = 299792458.0;

namespace {

/// One satellite: its propagator, its gateway and its ISL neighbours.
struct satellite_link {
  std::unique_ptr<ntn_orbital_compute_module> ocm;
  time_point                                  epoch;
  std::optional<geodetic_coordinates_t>       gateway;
  std::vector<unsigned>                       isl_peers;
  ntn_orbital_state                           state;
};

/// One-way delays of one satellite's F1 at one instant, in microseconds, and the satellite whose feeder carries it.
struct link_delays {
  double   feeder_us = 0.0;
  double   isl_us    = 0.0;
  unsigned via       = 0;
  double   f1_us() const { return feeder_us + isl_us; }
};

} // namespace

static double one_way_us(const state_vector& a, const state_vector& b)
{
  return norm((a - b).position) / SPEED_OF_LIGHT_M_S * 1e6;
}

/// Propagates every satellite to \c t. The ephemeris is only valid from its epoch, so an earlier \c t is clamped.
static void propagate_all(std::map<unsigned, satellite_link>& sats, time_point t)
{
  for (auto& [idx, sat] : sats) {
    // The UL sync validity only shapes the ta-Info quadratic fit, whose constant term is all that is used here.
    sat.state = sat.ocm->compute_orbital_state(std::max(t, sat.epoch), 5, true);
  }
}

/// One-way feeder-link delay of \c sat, when its gateway sees it at or above \c min_elevation_deg.
static std::optional<double> feeder_us(const satellite_link& sat, double min_elevation_deg)
{
  if (not sat.state.success or not sat.gateway or not sat.state.ta_info) {
    return std::nullopt;
  }
  const std::optional<double> elevation = compute_service_link_elevation(sat.state, *sat.gateway);
  if (not elevation or *elevation < min_elevation_deg) {
    return std::nullopt;
  }
  // ta_common from a gateway location is the feeder-link round trip (TS 38.300, Section 16.14.2.1).
  return sat.state.ta_info->ta_common / 2.0;
}

// ponytail: one ISL hop at most. A wider constellation needs a shortest-path search over the ISL graph.
static std::optional<link_delays>
compute_delays(const std::map<unsigned, satellite_link>& sats, unsigned idx, double min_elevation_deg)
{
  const satellite_link& sat = sats.at(idx);
  if (const auto direct = feeder_us(sat, min_elevation_deg)) {
    return link_delays{*direct, 0.0, idx};
  }
  std::optional<link_delays> best;
  for (unsigned peer_idx : sat.isl_peers) {
    const satellite_link& peer = sats.at(peer_idx);
    const auto            peer_feeder = feeder_us(peer, min_elevation_deg);
    if (not peer_feeder or not sat.state.success) {
      continue;
    }
    const link_delays via{*peer_feeder, one_way_us(sat.state.sat_ecef, peer.state.sat_ecef), peer_idx};
    if (not best or via.f1_us() < best->f1_us()) {
      best = via;
    }
  }
  return best;
}

static satellite_link make_link(const ocudu_ntn::ntn_satellite_config& cfg)
{
  satellite_link link;
  link.ocm   = std::make_unique<ntn_orbital_compute_module>(cfg.propagator_type);
  link.epoch = cfg.epoch_timestamp.value_or(std::chrono::system_clock::now());
  link.ocm->enqueue_ephemeris_info(ephemeris_info_update{link.epoch, cfg.ephemeris_info});
  if (cfg.ntn_gateway_location) {
    ntn_gateway_location_info gw{link.epoch, std::nullopt, *cfg.ntn_gateway_location, std::nullopt};
    link.ocm->enqueue_ntn_gw_location(gw);
    link.gateway = cfg.ntn_gateway_location;
  }
  return link;
}

/// Checks the routing on four satellites 600 km up: 1 straight above its gateway (2001.4 us); 2 without a gateway,
/// relaying over a 1000 km ISL (3335.6 us) to 1; 3 with its gateway on the far side of the Earth, relaying the same
/// way; 4 with that gateway and no ISL, so no path.
static int self_test()
{
  const time_point                epoch          = std::chrono::system_clock::now();
  static constexpr double         polar_radius_m = 6356752.3;
  const geodetic_coordinates_t    north_pole{90.0, 0.0, 0.0};
  const geodetic_coordinates_t    south_pole{-90.0, 0.0, 0.0};
  ocudu_ntn::ntn_satellite_config cfg{};
  cfg.epoch_timestamp = epoch;
  cfg.propagator_type = orbit_propagator_type::keplerian;
  auto add = [&](std::map<unsigned, satellite_link>& sats, unsigned idx, double y, std::optional<geodetic_coordinates_t> gw) {
    cfg.satellite_index      = idx;
    cfg.ephemeris_info       = ecef_coordinates_t{0, y, polar_radius_m + 600e3, 0, 7560, 0};
    cfg.ntn_gateway_location = gw;
    sats.emplace(idx, make_link(cfg));
  };
  std::map<unsigned, satellite_link> sats;
  add(sats, 1, 0, north_pole);
  add(sats, 2, 1000e3, std::nullopt);
  add(sats, 3, -1000e3, south_pole);
  add(sats, 4, 0, south_pole);
  sats.at(2).isl_peers = {1};
  sats.at(3).isl_peers = {4, 1};
  propagate_all(sats, epoch);

  const auto d1 = compute_delays(sats, 1, 10.0);
  const auto d2 = compute_delays(sats, 2, 10.0);
  const auto d3 = compute_delays(sats, 3, 10.0);
  const auto d4 = compute_delays(sats, 4, 10.0);
  const bool ok = d1 and d1->via == 1 and std::abs(d1->f1_us() - 2001.4) < 1.0 and d2 and d2->via == 1 and
                  std::abs(d2->isl_us - 3335.6) < 1.0 and std::abs(d2->f1_us() - 5337.0) < 2.0 and d3 and
                  d3->via == 1 and std::abs(d3->f1_us() - 5337.0) < 2.0 and not d4;
  std::printf("self test: direct=%.1fus, relayed=%.1fus via %u, gateway lost=%.1fus via %u, no path=%s -> %s\n",
              d1 ? d1->f1_us() : -1.0,
              d2 ? d2->f1_us() : -1.0,
              d2 ? d2->via : 0,
              d3 ? d3->f1_us() : -1.0,
              d3 ? d3->via : 0,
              d4 ? "path" : "none",
              ok ? "OK" : "FAIL");
  return ok ? 0 : 1;
}

int main(int argc, char** argv)
{
  CLI::App app("Prints the one-way F1 transport delay of each satellite-hosted gNB-DU");
  app.config_formatter(create_yaml_config_parser());
  app.allow_config_extras(CLI::config_extras_mode::ignore);
  std::string config_file;
  app.set_config("-c,", config_file, "YAML file holding the ntn.satellites list", false)->expected(1, 10);

  std::vector<ocudu::ntn_satellite_config> app_sats;
  CLI::App* ntn_subcmd = add_subcommand(app, "ntn", "Global NTN configuration")->configurable();
  configure_cli11_ntn_satellites_args(*ntn_subcmd, app_sats);

  std::vector<std::string> isl_links;
  unsigned                 period_ms         = 100;
  double                   duration_s        = 0;
  double                   min_gw_elevation  = 10.0;
  bool                     run_self_test     = false;
  app.add_option("--isl", isl_links, "A:B, an inter-satellite link between satellites A and B (both ways)");
  app.add_option("--min_gw_elevation", min_gw_elevation, "Lowest elevation at which a gateway holds a feeder link [deg]")
      ->check(CLI::Range(0.0, 90.0));
  app.add_option("--period_ms", period_ms, "Print period")->check(CLI::Range(10U, 60000U));
  app.add_option("--duration_s", duration_s, "Stop after this long, 0 runs forever");
  app.add_flag("--self_test", run_self_test, "Check the delay geometry and exit");
  CLI11_PARSE(app, argc, argv);

  if (run_self_test) {
    return self_test();
  }

  std::vector<ocudu_ntn::ntn_satellite_config> sat_cfgs;
  add_global_ntn_satellites(app_sats, sat_cfgs);
  if (sat_cfgs.empty()) {
    std::fprintf(stderr, "no ntn.satellites in the configuration\n");
    return 1;
  }
  std::map<unsigned, satellite_link> sats;
  for (const auto& cfg : sat_cfgs) {
    sats.emplace(cfg.satellite_index, make_link(cfg));
  }

  for (const std::string& link : isl_links) {
    unsigned a = 0;
    unsigned b = 0;
    if (std::sscanf(link.c_str(), "%u:%u", &a, &b) != 2 or a == b or not sats.count(a) or not sats.count(b)) {
      std::fprintf(stderr, "invalid --isl '%s', expected A:B with both in ntn.satellites\n", link.c_str());
      return 1;
    }
    sats.at(a).isl_peers.push_back(b);
    sats.at(b).isl_peers.push_back(a);
  }

  const time_point start = std::chrono::system_clock::now();
  for (time_point next = start;; next += std::chrono::milliseconds(period_ms)) {
    std::this_thread::sleep_until(next);
    const time_point now = std::chrono::system_clock::now();
    if (duration_s > 0 and std::chrono::duration<double>(now - start).count() >= duration_s) {
      return 0;
    }
    propagate_all(sats, now);
    const long long unix_ms =
        std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count();
    for (const auto& [idx, sat] : sats) {
      if (const auto d = compute_delays(sats, idx, min_gw_elevation)) {
        std::printf("%lld %u %.1f %.1f %.1f %u\n", unix_ms, idx, d->f1_us(), d->feeder_us, d->isl_us, d->via);
      } else {
        std::printf("%lld %u -1 0 0 -1\n", unix_ms, idx);
      }
    }
    std::fflush(stdout);
  }
}
