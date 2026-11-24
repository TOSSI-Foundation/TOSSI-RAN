// SPDX-FileCopyrightText: 2026 TOSSI Foundation
// SPDX-License-Identifier: Apache-2.0

#include "apps/services/sensing/sensing_service.h"
#include "ocudu/phy/lower/sensing_tap.h"
#include "fmt/format.h"
#include <csignal>
#include <dlfcn.h>
#include <pthread.h>

using namespace ocudu;
using namespace app_services;

/// JSON string literal of s.
static std::string json_str(const std::string& s)
{
  std::string out = "\"";
  for (char c : s) {
    switch (c) {
      case '"':
        out += "\\\"";
        break;
      case '\\':
        out += "\\\\";
        break;
      default:
        if (static_cast<unsigned char>(c) < 0x20) {
          out += fmt::format("\\u{:04x}", c);
        } else {
          out += c;
        }
    }
  }
  return out + "\"";
}

/// Blocks the gNB's process signals in the calling thread while it lives. The sensing function's runtime creates its
/// threads from this thread, and they inherit the mask, so SIGINT, SIGTERM, SIGHUP and SIGALRM keep reaching the gNB's
/// own threads and handlers.
namespace {
class block_process_signals
{
public:
  block_process_signals()
  {
    sigset_t set;
    sigemptyset(&set);
    for (int s : {SIGINT, SIGTERM, SIGHUP, SIGALRM, SIGQUIT, SIGUSR1, SIGUSR2}) {
      sigaddset(&set, s);
    }
    pthread_sigmask(SIG_BLOCK, &set, &old);
  }
  ~block_process_signals() { pthread_sigmask(SIG_SETMASK, &old, nullptr); }

private:
  sigset_t old;
};
} // namespace

std::unique_ptr<sensing_service> sensing_service::create(const sensing_appconfig& cfg, bool& error)
{
  error = false;
  if (!cfg.enabled) {
    return nullptr;
  }
  if (cfg.senf_addr.empty()) {
    fmt::print("Sensing: sensing.senf_addr is not set\n");
    error = true;
    return nullptr;
  }
  sensing_tap* tap = sensing_tap::create(cfg.ring_size_mb, cfg.tap_file);
  if (tap == nullptr) {
    fmt::print("Sensing: cannot create the sensing tap ring\n");
    error = true;
    return nullptr;
  }
  void* lib;
  {
    block_process_signals blocked;
    lib = ::dlopen(cfg.library.c_str(), RTLD_NOW | RTLD_LOCAL);
  }
  if (lib == nullptr) {
    fmt::print("Sensing: cannot load {}: {}\n", cfg.library, ::dlerror());
    error = true;
    return nullptr;
  }
  // The library is a Go runtime: it is never unloaded.
  void* start_fn = ::dlsym(lib, "senf_sensing_start");
  void* stop_fn  = ::dlsym(lib, "senf_sensing_stop");
  if (start_fn == nullptr || stop_fn == nullptr) {
    fmt::print("Sensing: {} is not a sensing function library\n", cfg.library);
    error = true;
    return nullptr;
  }
  fmt::print("Sensing: tap ring {} MiB{}{}, library {}\n",
             cfg.ring_size_mb,
             cfg.tap_file.empty() ? "" : ", shared as ",
             cfg.tap_file,
             cfg.library);
  return std::unique_ptr<sensing_service>(new sensing_service(cfg, *tap, start_fn, stop_fn));
}

sensing_service::sensing_service(const sensing_appconfig& cfg_, sensing_tap& tap_, void* start_fn_, void* stop_fn_) :
  cfg(cfg_),
  tap(tap_),
  start_fn(reinterpret_cast<start_func>(start_fn_)),
  stop_fn(reinterpret_cast<stop_func>(stop_fn_))
{
}

sensing_service::~sensing_service()
{
  stop();
}

bool sensing_service::start(const sensing_gnb_info& info)
{
  if (running) {
    return true;
  }
  if (cfg.array_nh * cfg.array_nv > info.nof_antennas_ul) {
    fmt::print("Sensing: the {}x{} array has more elements than the cell's {} receive antennas\n",
               cfg.array_nh,
               cfg.array_nv,
               info.nof_antennas_ul);
  }
  std::string phases = "[";
  for (size_t i = 0; i != cfg.port_phase_deg.size(); ++i) {
    phases += fmt::format("{}{}", i ? "," : "", cfg.port_phase_deg[i]);
  }
  phases += "]";
  std::string json = fmt::format(
      "{{\"senf_addr\":{},\"senf_port\":{},\"bind_addr\":{},\"ppid\":{},\"dscp\":{},\"plmn\":{},\"gnb_id\":{},"
      "\"gnb_id_bit_length\":{},\"ran_node_name\":{},\"area_radius_m\":{},\"area_min_altitude_m\":{},"
      "\"area_max_altitude_m\":{},\"position_uncertainty_m\":{},"
      "\"numerology\":{},\"nof_prbs\":{},\"array_nh\":{},\"array_nv\":{},"
      "\"latitude\":{},\"longitude\":{},\"height_m\":{},\"bearing_deg\":{},\"port_phase_deg\":{},"
      "\"range_offset_m\":{},\"dets_file\":{},\"log_file\":{},\"threads\":{}}}",
      json_str(cfg.senf_addr),
      cfg.senf_port,
      json_str(cfg.bind_addr),
      cfg.ppid,
      cfg.dscp,
      json_str(info.plmn),
      info.gnb_id,
      info.gnb_id_bit_length,
      json_str(info.ran_node_name),
      cfg.area_radius_m,
      cfg.area_min_altitude_m,
      cfg.area_max_altitude_m,
      cfg.position_uncertainty_m,
      info.numerology,
      info.nof_prbs,
      cfg.array_nh,
      cfg.array_nv,
      cfg.latitude,
      cfg.longitude,
      cfg.height_m,
      cfg.bearing_deg,
      phases,
      cfg.range_offset_m,
      json_str(cfg.dets_file),
      json_str(cfg.log_file),
      cfg.threads);
  int ret;
  {
    block_process_signals blocked;
    ret = start_fn(tap.memory(), tap.memory_size(), json.c_str());
  }
  if (ret != 0) {
    fmt::print("Sensing: the sensing function did not start ({})\n", ret);
    return false;
  }
  running = true;
  fmt::print("Sensing: started, gNB {} (PLMN {}) reporting to the SenF at {}:{}, array {}x{}, mu={} {} PRBs\n",
             info.gnb_id,
             info.plmn,
             cfg.senf_addr,
             cfg.senf_port,
             cfg.array_nh,
             cfg.array_nv,
             info.numerology,
             info.nof_prbs);
  return true;
}

void sensing_service::stop()
{
  if (!running) {
    return;
  }
  stop_fn();
  running = false;
  fmt::print("Sensing: stopped\n");
}
