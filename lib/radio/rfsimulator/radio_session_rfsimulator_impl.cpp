// SPDX-FileCopyrightText: Copyright (C) 2021-2026 Software Radio Systems Limited
// SPDX-License-Identifier: BSD-3-Clause-Open-MPI

#include "radio_session_rfsimulator_impl.h"
#include "rfsim_shim.h"
#include "ocudu/gateways/baseband/buffer/baseband_gateway_buffer_reader.h"
#include "ocudu/gateways/baseband/buffer/baseband_gateway_buffer_writer.h"
#include "ocudu/ocudulog/ocudulog.h"
#include "ocudu/ocuduvec/zero.h"
#include <algorithm>
#include <cmath>
#include <thread>
#include <string>

using namespace ocudu;

static_assert(sizeof(ci16_t) == sizeof(c16_t), "Baseband buffers must match the rfsimulator sample format");

static constexpr const char* DEFAULT_SERVER_PORT = "4043";

namespace {

void log_sink(int level, const char* message)
{
  static ocudulog::basic_logger& log = ocudulog::fetch_basic_logger("RF");

  // The text must be owned before it reaches the logger: `message` points at a stack buffer inside
  // rfsim_log(), and the logger formats its arguments later on its own thread, by which point that frame
  // is gone.
  std::string_view view(message);
  while (!view.empty() && (view.back() == '\n')) {
    view.remove_suffix(1);
  }
  std::string text(view);

  switch (level) {
    case 0:
      log.error("rfsim: {}", text);
      break;
    case 1:
      log.warning("rfsim: {}", text);
      break;
    case 2:
      log.info("rfsim: {}", text);
      break;
    default:
      log.debug("rfsim: {}", text);
      break;
  }
}

void apply_device_args(const std::string&      args,
                       ocudulog::basic_logger& logger,
                       bool&                   client_role,
                       bool&                   realtime,
                       bool&                   channel_model_enabled,
                       bool&                   rx_trace,
                       std::string&            server_port)
{
  size_t pos = 0;
  while (pos < args.size()) {
    size_t end = args.find_first_of(", ", pos);
    if (end == std::string::npos) {
      end = args.size();
    }

    std::string_view item(args.data() + pos, end - pos);
    pos = end + 1;
    if (item.empty()) {
      continue;
    }

    // Bare flags.
    if (item == "realtime") {
      realtime = true;
      continue;
    }
    if (item == "rxtrace") {
      rx_trace = true;
      continue;
    }

    size_t sep = item.find('=');
    if (sep == std::string_view::npos) {
      logger.warning("Ignoring rfsimulator argument '{}': expected name=value.", item);
      continue;
    }

    std::string name(item.substr(0, sep));
    std::string value(item.substr(sep + 1));
    if (name == "serveraddr") {
      client_role = (value != "server") && (value != "enb");
    }
    if (name == "options") {
      channel_model_enabled = (value.find("chanmod") != std::string::npos);
    }
    if (name == "serverport") {
      server_port = value;
    }
    rfsim_config_set(name.c_str(), value.c_str());
  }
}

}

radio_session_rfsimulator_impl::radio_session_rfsimulator_impl(const radio_configuration::radio& config,
                                                               task_executor&        async_task_executor,
                                                               radio_event_notifier& notification_handler) :
  logger(ocudulog::fetch_basic_logger("RF"))
{
  if (config.tx_streams.empty() || (config.tx_streams.size() != config.rx_streams.size()) ||
      (config.tx_streams.size() > RFSIM_SHIM_MAX_STREAMS)) {
    logger.error("The rfsimulator radio needs between 1 and {} streams, with as many transmit as receive streams.",
                 RFSIM_SHIM_MAX_STREAMS);
    return;
  }

  rfsim_set_log_sink(log_sink);
  rfsim_set_log_level(static_cast<int>(config.log_level) >= static_cast<int>(ocudulog::basic_levels::debug) ? 3 : 2);

  rfsim_config_set("serveraddr", "server");
  rfsim_config_set("serverport", DEFAULT_SERVER_PORT);
  bool        client_role           = false;
  bool        realtime              = false;
  bool        channel_model_enabled = false;
  bool        rx_trace_enabled      = false;
  std::string server_port           = DEFAULT_SERVER_PORT;
  apply_device_args(config.args, logger, client_role, realtime, channel_model_enabled, rx_trace_enabled, server_port);

  for (unsigned i_stream = 0, e = config.tx_streams.size(); i_stream != e; ++i_stream) {
    // A client connects every stream to the same server. A server cannot listen twice on one port, so each further
    // stream takes the next one.
    if (!client_role) {
      rfsim_config_set("serverport", std::to_string(std::stoul(server_port) + i_stream).c_str());
    }
    streams.push_back(std::make_unique<rf_stream>(i_stream,
                                                  config,
                                                  config.tx_streams[i_stream],
                                                  config.rx_streams[i_stream],
                                                  client_role,
                                                  channel_model_enabled,
                                                  rx_trace_enabled,
                                                  realtime));
    if (!streams.back()->is_successful()) {
      return;
    }
  }

  successful = true;
}

radio_session_rfsimulator_impl::rf_stream::rf_stream(unsigned                           stream_id_,
                                                     const radio_configuration::radio&  config,
                                                     const radio_configuration::stream& tx_stream,
                                                     const radio_configuration::stream& rx_stream,
                                                     bool                               client_role_,
                                                     bool                               channel_model_enabled_,
                                                     bool                               rx_trace_enabled_,
                                                     bool                               realtime) :
  logger(ocudulog::fetch_basic_logger("RF")),
  stream_id(stream_id_),
  device({}),
  oai_config({}),
  client_role(client_role_),
  channel_model_enabled(channel_model_enabled_),
  rx_trace_enabled(rx_trace_enabled_)
{
  if (realtime && std::isfinite(config.sampling_rate_Hz) && (config.sampling_rate_Hz > 0.0)) {
    pace_sample_period_s = 1.0 / config.sampling_rate_Hz;
    pace_enabled         = true;
    logger.info("rfsimulator stream {} paced to real time at {:.3f} Msps.", stream_id, config.sampling_rate_Hz / 1e6);
  }

  oai_config.ru_id                       = 0;
  oai_config.tx_num_channels             = tx_stream.channels.size();
  oai_config.rx_num_channels             = rx_stream.channels.size();
  oai_config.sample_rate                 = config.sampling_rate_Hz;
  oai_config.tx_bw                       = config.sampling_rate_Hz;
  oai_config.rx_bw                       = config.sampling_rate_Hz;
  oai_config.tx_freq[0]                  = tx_stream.channels[0].freq.center_frequency_Hz;
  oai_config.rx_freq[0]                  = rx_stream.channels[0].freq.center_frequency_Hz;
  oai_config.command_line_sample_advance = 0;

  rfsim_select_stream(stream_id);
  if (device_init(&device, &oai_config) != 0) {
    logger.error("Failed to initialise rfsimulator stream {}.", stream_id);
    return;
  }

  successful = true;
}

bool radio_session_rfsimulator_impl::set_ntn_channel(unsigned stream_id,
                                                     double   one_way_delay_us,
                                                     double   delay_drift_us_per_s,
                                                     double   service_drift_us_per_s,
                                                     bool     emulate_doppler,
                                                     bool     link_up,
                                                     double   path_gain_db)
{
  if (stream_id >= streams.size()) {
    return false;
  }
  return streams[stream_id]->set_ntn_channel(
      one_way_delay_us, delay_drift_us_per_s, service_drift_us_per_s, emulate_doppler, link_up, path_gain_db);
}

bool radio_session_rfsimulator_impl::rf_stream::set_ntn_channel(double one_way_delay_us,
                                                                double delay_drift_us_per_s,
                                                                double service_drift_us_per_s,
                                                                bool   emulate_doppler,
                                                                bool   link_up,
                                                                double path_gain_db)
{
  ntn_link_up.store(link_up, std::memory_order_relaxed);
  tx_amplitude_gain.store(std::pow(10.0, path_gain_db / 20.0), std::memory_order_relaxed);

  // The channel is only in the receive path when the rfsimulator was started with the chanmod option; without it
  // the vendored simulator never creates a channel model and the values below would go nowhere.
  if (!channel_model_enabled) {
    return false;
  }

  rfsim_select_stream(stream_id);
  rfsim_set_ntn_channel(one_way_delay_us, delay_drift_us_per_s, link_up);

  // Doppler is a matched pair: a Rel-17 NTN UE pre-compensates the uplink Doppler it derives from SIB19,
  // and the channel then removes what the UE put in.
  ntn_doppler_enabled.store(emulate_doppler, std::memory_order_relaxed);
  if (emulate_doppler) {
    const double one_way_rate = -(0.5 * service_drift_us_per_s * 1e-6);
    rfsim_set_ntn_doppler(one_way_rate * oai_config.rx_freq[0]);
    tx_doppler_hz.store(one_way_rate * oai_config.tx_freq[0], std::memory_order_relaxed);
  }
  return true;
}

radio_session_rfsimulator_impl::~radio_session_rfsimulator_impl()
{
  for (auto& stream : streams) {
    stream->end();
  }
}

void radio_session_rfsimulator_impl::start(baseband_gateway_timestamp init_time)
{
  for (auto& stream : streams) {
    stream->start(init_time);
  }
}

void radio_session_rfsimulator_impl::stop()
{
  for (auto& stream : streams) {
    stream->stop();
  }
}

void radio_session_rfsimulator_impl::rf_stream::end()
{
  if (started) {
    rfsim_select_stream(stream_id);
    device.trx_end_func(&device);
    started = false;
  }
}

void radio_session_rfsimulator_impl::rf_stream::start(baseband_gateway_timestamp init_time)
{
  ts_offset = init_time;

  rfsim_select_stream(stream_id);
  if (device.trx_start_func(&device) != 0) {
    logger.error("Failed to start rfsimulator stream {}.", stream_id);
    return;
  }
  started = true;

  if (!client_role) {
    logger.info("rfsimulator stream {} listening, waiting for UEs to connect.", stream_id);
    return;
  }

  unsigned nof_rx_channels = oai_config.rx_num_channels;
  ci16_t   scratch[RADIO_MAX_NOF_CHANNELS];
  void*    buffers[RADIO_MAX_NOF_CHANNELS];
  for (unsigned i_channel = 0; i_channel != nof_rx_channels; ++i_channel) {
    buffers[i_channel] = &scratch[i_channel];
  }
  openair0_timestamp_t ts = 0;
  device.trx_read_func(&device, &ts, buffers, 1, nof_rx_channels);
  ts_offset = init_time - static_cast<baseband_gateway_timestamp>(ts);
  logger.info("rfsimulator stream {} connected, peer clock at {} samples.", stream_id, ts);
}

void radio_session_rfsimulator_impl::rf_stream::stop()
{
  if (pace_enabled && (pace_total_count != 0)) {
    const double late_pct = 100.0 * static_cast<double>(pace_late_count) / pace_total_count;
    const double slip_ms  = std::chrono::duration<double, std::milli>(pace_max_slip).count();
    if (pace_late_count != 0) {
      logger.warning("rfsimulator stream {} real-time pacing: {} of {} transmit blocks were late ({:.1f}%), worst "
                     "slip {:.3f} ms.",
                     stream_id,
                     pace_late_count,
                     pace_total_count,
                     late_pct,
                     slip_ms);
    } else {
      logger.info("rfsimulator stream {} real-time pacing: held real time for all {} transmit blocks.",
                  stream_id,
                  pace_total_count);
    }
  }

  stopped.store(true);
}

void radio_session_rfsimulator_impl::rf_stream::apply_tx_doppler(span<ci16_t> samples)
{
  const double doppler_hz = tx_doppler_hz.load(std::memory_order_relaxed);
  if ((doppler_hz == 0.0) || (oai_config.sample_rate <= 0.0)) {
    return;
  }

  // Incremental rotator rather than a cos/sin per sample: at 15.36 Msps the trigonometry would dominate. It is
  // renormalised periodically because repeated complex multiplication slowly loses unit magnitude.
  const double phase_inc = 2.0 * M_PI * doppler_hz / oai_config.sample_rate;
  const double step_re   = std::cos(phase_inc);
  const double step_im   = std::sin(phase_inc);

  double rot_re = std::cos(tx_doppler_phase);
  double rot_im = std::sin(tx_doppler_phase);

  for (unsigned i = 0, e = samples.size(); i != e; ++i) {
    const double in_re = samples[i].real();
    const double in_im = samples[i].imag();

    samples[i] = {static_cast<int16_t>(std::lround(std::clamp(in_re * rot_re - in_im * rot_im, -32768.0, 32767.0))),
                  static_cast<int16_t>(std::lround(std::clamp(in_re * rot_im + in_im * rot_re, -32768.0, 32767.0)))};

    const double next_re = rot_re * step_re - rot_im * step_im;
    rot_im               = rot_re * step_im + rot_im * step_re;
    rot_re               = next_re;

    if ((i & 0x1fffU) == 0x1fffU) {
      const double inv = 1.0 / std::sqrt(rot_re * rot_re + rot_im * rot_im);
      rot_re *= inv;
      rot_im *= inv;
    }
  }

  // Carry the phase across calls. Resetting it here would reintroduce exactly the discontinuity that made the
  // RU CFO path unusable.
  tx_doppler_phase = std::fmod(tx_doppler_phase + phase_inc * samples.size(), 2.0 * M_PI);
}

void radio_session_rfsimulator_impl::rf_stream::pace_to_timestamp(baseband_gateway_timestamp ts)
{
  if (!pace_origin_valid) {
    pace_origin_tp    = std::chrono::steady_clock::now();
    pace_origin_ts    = ts;
    pace_origin_valid = true;
    return;
  }

  if (ts <= pace_origin_ts) {
    return;
  }

  const double elapsed_s = static_cast<double>(ts - pace_origin_ts) * pace_sample_period_s;
  const auto   deadline =
      pace_origin_tp +
      std::chrono::duration_cast<std::chrono::steady_clock::duration>(std::chrono::duration<double>(elapsed_s));
  const auto now = std::chrono::steady_clock::now();

  ++pace_total_count;

  // Running behind already: record how far and carry on rather than sleeping into an ever-growing backlog.
  if (now >= deadline) {
    const auto slip = std::chrono::duration_cast<std::chrono::nanoseconds>(now - deadline);
    if (slip > pace_max_slip) {
      pace_max_slip = slip;
    }
    ++pace_late_count;
    return;
  }

  std::this_thread::sleep_until(deadline);
}

baseband_gateway_receiver::metadata
radio_session_rfsimulator_impl::rf_stream::receive(baseband_gateway_buffer_writer& data)
{
  unsigned nof_channels = data.get_nof_channels();
  unsigned nof_samples  = data.get_nof_samples();

  if (stopped.load()) {
    for (unsigned i_channel = 0; i_channel != nof_channels; ++i_channel) {
      ocuduvec::zero(data.get_channel_buffer(i_channel));
    }
    metadata md = {.ts = ts_offset};
    return md;
  }

  void* buffers[RADIO_MAX_NOF_CHANNELS];
  for (unsigned i_channel = 0; i_channel != nof_channels; ++i_channel) {
    buffers[i_channel] = data.get_channel_buffer(i_channel).data();
  }

  openair0_timestamp_t ts = 0;
  rfsim_select_stream(stream_id);
  int nread = device.trx_read_func(&device, &ts, buffers, nof_samples, nof_channels);

  // Wire-entry trace, enabled with "rxtrace" in device_args.
  if (rx_trace_enabled) {
    span<const ci16_t> ch0 = data.get_channel_buffer(0);
    int32_t            peak = 0;
    int64_t            energy = 0;
    for (unsigned i = 0, e = ch0.size(); i != e; ++i) {
      const int32_t re = ch0[i].real();
      const int32_t im = ch0[i].imag();
      const int32_t m2 = re * re + im * im;
      energy += m2;
      peak = std::max(peak, m2);
    }
    // Report the loudest block in the window, not a sampled one: the uplink is silent in most 1 ms blocks
    // (the UE only transmits in its granted slots), so sampling every Nth block reads zero almost always.
    const double rms = ch0.empty() ? 0.0 : std::sqrt(static_cast<double>(energy) / ch0.size());
    rx_trace_peak = std::max(rx_trace_peak, std::sqrt(static_cast<double>(peak)) / 32768.0);
    rx_trace_rms  = std::max(rx_trace_rms, rms / 32768.0);
    rx_trace_short += (nread > 0 && static_cast<unsigned>(nread) < nof_samples) ? 1 : 0;
    if (++rx_trace_count % 500 == 0) {
      logger.info("rxtrace: asked {} got {} short {} of 500  peak_amp {:.5f} rms {:.5f}",
                  nof_samples,
                  nread,
                  rx_trace_short,
                  rx_trace_peak,
                  rx_trace_rms);
      rx_trace_peak  = 0.0;
      rx_trace_rms   = 0.0;
      rx_trace_short = 0;
    }
  }

  metadata md = {.ts = static_cast<baseband_gateway_timestamp>(ts) + ts_offset};
  return md;
}

void radio_session_rfsimulator_impl::rf_stream::transmit(const baseband_gateway_buffer_reader&        data,
                                                         const baseband_gateway_transmitter_metadata& md)
{
  if (stopped.load()) {
    return;
  }

  if (pace_enabled) {
    pace_to_timestamp(md.ts);
  }

  unsigned nof_channels = data.get_nof_channels();
  unsigned nof_samples  = data.get_nof_samples();

  void* buffers[RADIO_MAX_NOF_CHANNELS];

  // Below the horizon there is no line of sight, so transmit silence rather than a clean carrier. The UE then
  // loses sync the way it would against a real setting satellite, instead of holding a link that geometry says
  // cannot exist.
  const bool link_up = ntn_link_up.load(std::memory_order_relaxed);

  if (!link_up) {
    tx_scratch.resize(nof_channels);
    for (unsigned i_channel = 0; i_channel != nof_channels; ++i_channel) {
      tx_scratch[i_channel].assign(data.get_channel_buffer(i_channel).size(), ci16_t{});
      buffers[i_channel] = tx_scratch[i_channel].data();
    }
  } else if (const double gain = tx_amplitude_gain.load(std::memory_order_relaxed);
             ntn_doppler_enabled.load(std::memory_order_relaxed) || gain != 1.0) {
    // Copy out before scaling or rotating: the caller owns the buffer and reuses it.
    tx_scratch.resize(nof_channels);
    for (unsigned i_channel = 0; i_channel != nof_channels; ++i_channel) {
      span<const ci16_t> in = data.get_channel_buffer(i_channel);
      tx_scratch[i_channel].assign(in.begin(), in.end());
      buffers[i_channel] = tx_scratch[i_channel].data();
      if (gain != 1.0) {
        for (ci16_t& s : tx_scratch[i_channel]) {
          s = {static_cast<int16_t>(std::lround(std::clamp(s.real() * gain, -32768.0, 32767.0))),
               static_cast<int16_t>(std::lround(std::clamp(s.imag() * gain, -32768.0, 32767.0)))};
        }
      }
    }
    if (ntn_doppler_enabled.load(std::memory_order_relaxed)) {
      // One rotator drives every channel, so the phase must advance once, not once per channel.
      const double phase_before = tx_doppler_phase;
      for (unsigned i_channel = 0; i_channel != nof_channels; ++i_channel) {
        tx_doppler_phase = phase_before;
        apply_tx_doppler(tx_scratch[i_channel]);
      }
    }
  } else {
    for (unsigned i_channel = 0; i_channel != nof_channels; ++i_channel) {
      buffers[i_channel] = const_cast<ci16_t*>(data.get_channel_buffer(i_channel).data());
    }
  }

  rfsim_select_stream(stream_id);
  device.trx_write_func(&device,
                        static_cast<openair0_timestamp_t>(md.ts - ts_offset),
                        buffers,
                        nof_samples,
                        nof_channels,
                        TX_BURST_START_AND_END);
}
