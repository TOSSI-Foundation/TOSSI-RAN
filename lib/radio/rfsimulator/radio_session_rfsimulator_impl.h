// SPDX-FileCopyrightText: Copyright (C) 2021-2026 Software Radio Systems Limited
// SPDX-FileCopyrightText: 2026 TOSSI Foundation
// SPDX-License-Identifier: BSD-3-Clause-Open-MPI

#pragma once

#include "ocudu/gateways/baseband/baseband_gateway_receiver.h"
#include "ocudu/gateways/baseband/baseband_gateway_transmitter.h"
#include "ocudu/radio/radio_session.h"
#include "ocudu/support/executors/task_executor.h"
#include "ocudu/adt/complex.h"
#include "ocudu/adt/span.h"
#include <atomic>
#include <chrono>
#include <memory>
#include <vector>

#include "common_lib.h"

namespace ocudu {

/// rfsimulator radio session. Each stream, one per cell, is its own rfsimulator connection with its own emulated
/// NTN channel.
class radio_session_rfsimulator_impl : public radio_session, public radio_management_plane
{
public:
  radio_session_rfsimulator_impl() = delete;

  radio_session_rfsimulator_impl(const radio_configuration::radio& config,
                                 task_executor&                    async_task_executor,
                                 radio_event_notifier&             notification_handler);

  ~radio_session_rfsimulator_impl() override;

  bool is_successful() const { return successful; }

  radio_management_plane& get_management_plane() override { return *this; }

  baseband_gateway& get_baseband_gateway(unsigned stream_id) override
  {
    ocudu_assert(stream_id < streams.size(), "Stream {} out of the {} configured.", stream_id, streams.size());
    return *streams[stream_id];
  }

  baseband_gateway_timestamp read_current_time() override { return 0; }

  void start(baseband_gateway_timestamp init_time) override;

  void stop() override;

  bool set_tx_gain(unsigned port_id, double gain_dB) override { return true; }
  bool set_rx_gain(unsigned port_id, double gain_dB) override { return true; }
  bool set_tx_freq(unsigned stream_id, double center_freq_Hz) override { return true; }
  bool set_rx_freq(unsigned stream_id, double center_freq_Hz) override { return true; }

  bool set_ntn_channel(unsigned stream_id,
                       double   one_way_delay_us,
                       double   delay_drift_us_per_s,
                       double   service_drift_us_per_s,
                       bool     emulate_doppler,
                       bool     link_up,
                       double   path_gain_db) override;

private:
  /// One rfsimulator connection carrying one stream.
  class rf_stream : public baseband_gateway, public baseband_gateway_transmitter, public baseband_gateway_receiver
  {
  public:
    rf_stream(unsigned                           stream_id_,
              const radio_configuration::radio&  config,
              const radio_configuration::stream& tx_stream,
              const radio_configuration::stream& rx_stream,
              bool                               client_role_,
              bool                               channel_model_enabled_,
              bool                               rx_trace_enabled_,
              bool                               realtime);

    bool is_successful() const { return successful; }

    baseband_gateway_transmitter& get_transmitter() override { return *this; }
    baseband_gateway_receiver&    get_receiver() override { return *this; }

    metadata receive(baseband_gateway_buffer_writer& data) override;

    void transmit(const baseband_gateway_buffer_reader& data, const baseband_gateway_transmitter_metadata& md) override;

    void start(baseband_gateway_timestamp init_time);
    void stop();
    void end();

    bool set_ntn_channel(double one_way_delay_us,
                         double delay_drift_us_per_s,
                         double service_drift_us_per_s,
                         bool   emulate_doppler,
                         bool   link_up,
                         double path_gain_db);

  private:
    // \brief Downlink NTN Doppler applied to the transmitted carrier.
    void apply_tx_doppler(span<ci16_t> samples);

    // \brief Real-time pacing.
    void pace_to_timestamp(baseband_gateway_timestamp ts);

    ocudulog::basic_logger& logger;
    const unsigned          stream_id;

    openair0_device_t device;
    openair0_config_t oai_config;

    baseband_gateway_timestamp ts_offset = 0;

    const bool client_role;
    /// Whether the rfsimulator applies a channel model at all, i.e. was configured with the chanmod option.
    const bool channel_model_enabled;
    /// Whether to trace what arrives at the rfsimulator receive entry. Set with "rxtrace" in device_args.
    const bool rx_trace_enabled;
    uint64_t   rx_trace_count = 0;
    double     rx_trace_peak  = 0.0;
    double     rx_trace_rms   = 0.0;
    unsigned   rx_trace_short = 0;

    /// Doppler for the transmit carrier, in Hz. Written from the DU control executor, read on the radio thread.
    std::atomic<double> tx_doppler_hz{0.0};
    /// Whether the NTN channel is rotating the carrier at all. Set from the cell's ntn.emulate_doppler.
    std::atomic<bool> ntn_doppler_enabled{false};
    // \brief Whether the satellite is above the horizon.
    std::atomic<bool> ntn_link_up{true};
    /// Linear amplitude gain of the transmitted samples, from the emulated path gain. One leaves them untouched.
    std::atomic<double> tx_amplitude_gain{1.0};
    /// Running transmit phase, in radians. Only ever touched on the radio thread.
    double tx_doppler_phase = 0.0;
    /// Scratch buffers: the caller's transmit buffer is const and may be reused, so the rotation cannot be done
    /// in place.
    std::vector<std::vector<ci16_t>> tx_scratch;

    bool                                  pace_enabled         = false;
    double                                pace_sample_period_s = 0.0;
    bool                                  pace_origin_valid    = false;
    std::chrono::steady_clock::time_point pace_origin_tp;
    baseband_gateway_timestamp            pace_origin_ts   = 0;
    uint64_t                              pace_total_count = 0;
    uint64_t                              pace_late_count  = 0;
    std::chrono::nanoseconds              pace_max_slip{0};

    std::atomic<bool> stopped    = {false};
    bool              successful = false;
    bool              started    = false;
  };

  ocudulog::basic_logger&                 logger;
  std::vector<std::unique_ptr<rf_stream>> streams;
  bool                                    successful = false;
};

}
