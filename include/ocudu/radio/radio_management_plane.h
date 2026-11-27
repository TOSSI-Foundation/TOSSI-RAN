// SPDX-FileCopyrightText: Copyright (C) 2021-2026 Software Radio Systems Limited
// SPDX-License-Identifier: BSD-3-Clause-Open-MPI

#pragma once

#include "ocudu/radio/radio_base.h"

namespace ocudu {

/// Defines a radio baseband unit management plane interface.
class radio_management_plane : public radio_base
{
public:
  /// \brief Set the transmission gain of a given port in runtime.
  /// \param[in] port_id Indicates the port identifier.
  /// \param[in] gain_dB Indicates the new gain.
  /// \return True if the operation is successful. Otherwise, false.
  /// \note The port identifier is indexed from stream ascending order and then port.
  virtual bool set_tx_gain(unsigned port_id, double gain_dB) = 0;

  /// \brief Set the reception gain of a given port in runtime.
  /// \param[in] port_id Indicates the port identifier.
  /// \param[in] gain_dB Indicates the new gain.
  /// \return True if the operation is successful. Otherwise, false.
  /// \note The port identifier is indexed from stream ascending order and then port.
  virtual bool set_rx_gain(unsigned port_id, double gain_dB) = 0;

  /// \brief Set the transmission center frequency of all ports related to a stream.
  /// \param[in] stream_id      Radio stream identifier.
  /// \param[in] center_freq_Hz New center frequency in Hertz.
  /// \return True if the operation is successful. Otherwise, false.
  virtual bool set_tx_freq(unsigned stream_id, double center_freq_Hz) = 0;

  /// \brief Set the reception center frequency of all ports related to a stream.
  /// \param[in] stream_id      Radio stream identifier.
  /// \param[in] center_freq_Hz New center frequency in Hertz.
  /// \return True if the operation is successful. Otherwise, false.
  virtual bool set_rx_freq(unsigned stream_id, double center_freq_Hz) = 0;

  /// \brief Sets the emulated NTN channel of a stream. Only simulated radios implement it.
  /// \param[in] stream_id              Radio stream identifier.
  /// \param[in] one_way_delay_us       Delay of the receive path, in microseconds.
  /// \param[in] delay_drift_us_per_s   Rate of change of that delay, in microseconds per second.
  /// \param[in] service_drift_us_per_s Rate of change of the service-link delay alone, for the Doppler shift.
  /// \param[in] emulate_doppler        Whether to rotate the carrier by the service-link Doppler.
  /// \param[in] link_up                Whether the satellite is above the horizon.
  /// \param[in] path_gain_db           Gain applied to the transmitted samples, in dB.
  /// \return True if the operation is successful. Otherwise, false.
  virtual bool set_ntn_channel(unsigned stream_id,
                               double   one_way_delay_us,
                               double   delay_drift_us_per_s,
                               double   service_drift_us_per_s,
                               bool     emulate_doppler,
                               bool     link_up,
                               double   path_gain_db)
  {
    return false;
  }
};

} // namespace ocudu
