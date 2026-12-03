// SPDX-FileCopyrightText: 2026 TOSSI Foundation
// SPDX-License-Identifier: Apache-2.0

#include "fapi_serializer_p7_ul.h"

using namespace ocudu;
using namespace ocudu::fapi_serial;


static void serialize_uci_correspondence(buffer_writer& w, const fapi::uci_part1_to_part2_correspondence& corr)
{
  uint16_t count = static_cast<uint16_t>(corr.part2.size());
  w.write_u16(count);
  for (uint16_t i = 0; i < count; ++i) {
    const auto& info = corr.part2[i];
    serialize_static_vector_u16(w, info.param_offsets);
    serialize_static_vector_u8(w, info.param_sizes);
    w.write_u16(info.part2_size_map_index);
  }
}

static void deserialize_uci_correspondence(buffer_reader& r, fapi::uci_part1_to_part2_correspondence& corr)
{
  uint16_t count = r.read_u16();
  corr.part2.clear();
  for (uint16_t i = 0; i < count; ++i) {
    fapi::uci_part1_to_part2_correspondence::part2_info info{};
    deserialize_static_vector_u16(r, info.param_offsets);
    deserialize_static_vector_u8(r, info.param_sizes);
    info.part2_size_map_index = r.read_u16();
    corr.part2.push_back(std::move(info));
  }
}


void fapi_serial::serialize(buffer_writer& w, const fapi::ul_prach_pdu& pdu)
{
  w.write_u8(pdu.num_prach_ocas);
  serialize_enum_u8(w, pdu.prach_format);
  w.write_u8(pdu.index_fd_ra);
  w.write_u8(pdu.prach_start_symbol);
  w.write_u16(pdu.num_cs);
  w.write_u32(pdu.handle);
  w.write_u8(pdu.num_fd_ra);
  serialize(w, pdu.preambles);
}

void fapi_serial::deserialize(buffer_reader& r, fapi::ul_prach_pdu& pdu)
{
  pdu.num_prach_ocas    = r.read_u8();
  deserialize_enum_u8(r, pdu.prach_format);
  pdu.index_fd_ra       = r.read_u8();
  pdu.prach_start_symbol = r.read_u8();
  pdu.num_cs            = r.read_u16();
  pdu.handle            = r.read_u32();
  pdu.num_fd_ra         = r.read_u8();
  deserialize(r, pdu.preambles);
}


static void serialize_pusch_data(buffer_writer& w, const fapi::ul_pusch_data& d)
{
  w.write_u8(d.rv_index);
  serialize(w, d.harq_process_id);
  w.write_bool(d.new_data);
  serialize(w, d.tb_size);
}

static void deserialize_pusch_data(buffer_reader& r, fapi::ul_pusch_data& d)
{
  d.rv_index = r.read_u8();
  deserialize(r, d.harq_process_id);
  d.new_data = r.read_bool();
  deserialize(r, d.tb_size);
}

static void serialize_pusch_uci(buffer_writer& w, const fapi::ul_pusch_uci& u)
{
  serialize(w, u.harq_ack_bit);
  serialize(w, u.csi_part1_bit);
  serialize_enum_u8(w, u.alpha_scaling);
  w.write_u8(u.beta_offset_harq_ack);
  w.write_u8(u.beta_offset_csi1);
  w.write_u8(u.beta_offset_csi2);
}

static void deserialize_pusch_uci(buffer_reader& r, fapi::ul_pusch_uci& u)
{
  deserialize(r, u.harq_ack_bit);
  deserialize(r, u.csi_part1_bit);
  deserialize_enum_u8(r, u.alpha_scaling);
  u.beta_offset_harq_ack = r.read_u8();
  u.beta_offset_csi1     = r.read_u8();
  u.beta_offset_csi2     = r.read_u8();
}

void fapi_serial::serialize(buffer_writer& w, const fapi::ul_pusch_pdu& pdu)
{
  serialize(w, pdu.rnti);
  w.write_u32(pdu.handle);
  serialize(w, pdu.bwp);
  serialize(w, pdu.scs);
  serialize(w, pdu.cp);
  w.write_float(pdu.target_code_rate);
  serialize_enum_u8(w, pdu.qam_mod_order);
  w.write_u8(pdu.mcs_index);
  serialize_enum_u8(w, pdu.mcs_table);
  w.write_u16(pdu.nid_pusch);
  w.write_u8(pdu.num_layers);
  serialize(w, pdu.ul_dmrs_symb_pos);
  serialize_enum_u8(w, pdu.dmrs_type);
  w.write_u16(pdu.pusch_dmrs_scrambling_id);

  uint8_t tp_idx = static_cast<uint8_t>(pdu.transform_precoding.index());
  w.write_u8(tp_idx);
  if (tp_idx == 0) {
    w.write_u16(std::get<fapi::ul_pusch_pdu::transform_precoding_enabled>(pdu.transform_precoding).pusch_dmrs_identity);
  } else {
    w.write_u8(
        std::get<fapi::ul_pusch_pdu::transform_precoding_disabled>(pdu.transform_precoding).num_dmrs_cdm_grps_no_data);
  }

  w.write_u8(pdu.nscid);
  serialize(w, pdu.dmrs_ports);
  serialize(w, pdu.resource_allocation_1.vrbs);
  w.write_u16(pdu.tx_direct_current_location);
  serialize(w, pdu.symbols);

  if (pdu.pusch_data.has_value()) {
    w.write_u8(1);
    serialize_pusch_data(w, pdu.pusch_data.value());
  } else {
    w.write_u8(0);
  }
  if (pdu.pusch_uci.has_value()) {
    w.write_u8(1);
    serialize_pusch_uci(w, pdu.pusch_uci.value());
  } else {
    w.write_u8(0);
  }

  serialize_enum_u8(w, pdu.ldpc_base_graph);
  serialize(w, pdu.tb_size_lbrm_bytes);

  if (pdu.uci_correspondence.has_value()) {
    w.write_u8(1);
    serialize_uci_correspondence(w, pdu.uci_correspondence.value());
  } else {
    w.write_u8(0);
  }

  if (pdu.rapid.has_value()) {
    w.write_u8(1);
    w.write_u8(pdu.rapid.value());
  } else {
    w.write_u8(0);
  }

  if (pdu.repetitions.has_value()) {
    w.write_u8(1);
    w.write_u8(pdu.repetitions->tb_over_ms_num_total_slots);
    w.write_u8(pdu.repetitions->tb_over_ms_remaining_slots);
  } else {
    w.write_u8(0);
  }

  if (pdu.harq_id != INVALID_HARQ_ID) {
    w.write_u8(1);
    serialize(w, pdu.harq_id);
  } else {
    w.write_u8(0);
  }
}

void fapi_serial::deserialize(buffer_reader& r, fapi::ul_pusch_pdu& pdu)
{
  deserialize(r, pdu.rnti);
  pdu.handle = r.read_u32();
  deserialize(r, pdu.bwp);
  deserialize(r, pdu.scs);
  deserialize(r, pdu.cp);
  pdu.target_code_rate = r.read_float();
  deserialize_enum_u8(r, pdu.qam_mod_order);
  pdu.mcs_index = r.read_u8();
  deserialize_enum_u8(r, pdu.mcs_table);
  pdu.nid_pusch  = r.read_u16();
  pdu.num_layers = r.read_u8();
  deserialize(r, pdu.ul_dmrs_symb_pos);
  deserialize_enum_u8(r, pdu.dmrs_type);
  pdu.pusch_dmrs_scrambling_id = r.read_u16();

  uint8_t tp_idx = r.read_u8();
  if (tp_idx == 0) {
    fapi::ul_pusch_pdu::transform_precoding_enabled tp;
    tp.pusch_dmrs_identity = r.read_u16();
    pdu.transform_precoding = tp;
  } else {
    fapi::ul_pusch_pdu::transform_precoding_disabled tp;
    tp.num_dmrs_cdm_grps_no_data = r.read_u8();
    pdu.transform_precoding = tp;
  }

  pdu.nscid = r.read_u8();
  deserialize(r, pdu.dmrs_ports);
  deserialize(r, pdu.resource_allocation_1.vrbs);
  pdu.tx_direct_current_location = r.read_u16();
  deserialize(r, pdu.symbols);

  if (r.read_u8()) {
    fapi::ul_pusch_data d{};
    deserialize_pusch_data(r, d);
    pdu.pusch_data = d;
  } else {
    pdu.pusch_data = std::nullopt;
  }
  if (r.read_u8()) {
    fapi::ul_pusch_uci u{};
    deserialize_pusch_uci(r, u);
    pdu.pusch_uci = u;
  } else {
    pdu.pusch_uci = std::nullopt;
  }

  deserialize_enum_u8(r, pdu.ldpc_base_graph);
  deserialize(r, pdu.tb_size_lbrm_bytes);

  if (r.read_u8()) {
    fapi::uci_part1_to_part2_correspondence corr{};
    deserialize_uci_correspondence(r, corr);
    pdu.uci_correspondence = corr;
  } else {
    pdu.uci_correspondence = std::nullopt;
  }

  if (r.read_u8()) {
    pdu.rapid = r.read_u8();
  } else {
    pdu.rapid = std::nullopt;
  }

  if (r.read_u8()) {
    fapi::ul_pusch_pdu::tti_bundling tb{};
    tb.tb_over_ms_num_total_slots = r.read_u8();
    tb.tb_over_ms_remaining_slots = r.read_u8();
    pdu.repetitions = tb;
  } else {
    pdu.repetitions = std::nullopt;
  }

  uint8_t has_ctx = r.read_u8();
  if (has_ctx) {
    deserialize(r, pdu.harq_id);
  } else {
    pdu.harq_id = INVALID_HARQ_ID;
  }
}


void fapi_serial::serialize(buffer_writer& w, const fapi::ul_pucch_pdu& pdu)
{
  serialize(w, pdu.rnti);
  w.write_u32(pdu.handle);
  serialize(w, pdu.bwp);
  serialize(w, pdu.scs);
  serialize(w, pdu.cp);
  serialize(w, pdu.prbs);
  serialize(w, pdu.symbols);
  if (pdu.second_hop_prb.has_value()) {
    w.write_u8(1);
    w.write_u16(pdu.second_hop_prb.value());
  } else {
    w.write_u8(0);
  }
  serialize_enum_u8(w, pdu.multi_slot_tx_indicator);

  uint8_t format_idx = static_cast<uint8_t>(pdu.format.index());
  w.write_u8(format_idx);
  switch (format_idx) {
    case 1: {
      const auto& f = std::get<fapi::ul_pucch_pdu_format_0>(pdu.format);
      w.write_u16(f.nid_pucch_hopping);
      w.write_u16(f.initial_cyclic_shift);
      w.write_bool(f.sr_present);
      serialize(w, f.bit_len_harq);
      break;
    }
    case 2: {
      const auto& f = std::get<fapi::ul_pucch_pdu_format_1>(pdu.format);
      w.write_u16(f.nid_pucch_hopping);
      w.write_u16(f.initial_cyclic_shift);
      w.write_u8(f.time_domain_occ_index);
      w.write_bool(f.sr_present);
      serialize(w, f.bit_len_harq);
      break;
    }
    case 3: {
      const auto& f = std::get<fapi::ul_pucch_pdu_format_2>(pdu.format);
      w.write_u16(f.nid_pucch_scrambling);
      w.write_u16(f.nid0_pucch_dmrs_scrambling);
      serialize_enum_u8(w, f.sr_bit_len);
      serialize(w, f.csi_part1_bit_length);
      serialize(w, f.bit_len_harq);
      break;
    }
    case 4: {
      const auto& f = std::get<fapi::ul_pucch_pdu_format_3>(pdu.format);
      w.write_bool(f.pi2_bpsk);
      w.write_u16(f.nid_pucch_hopping);
      w.write_u16(f.nid_pucch_scrambling);
      w.write_bool(f.add_dmrs_flag);
      w.write_u16(f.nid0_pucch_dmrs_scrambling);
      w.write_u8(f.m0_pucch_dmrs_cyclic_shift);
      serialize_enum_u8(w, f.sr_bit_len);
      serialize(w, f.csi_part1_bit_length);
      serialize(w, f.bit_len_harq);
      break;
    }
    case 5: {
      const auto& f = std::get<fapi::ul_pucch_pdu_format_4>(pdu.format);
      w.write_bool(f.pi2_bpsk);
      w.write_u16(f.nid_pucch_hopping);
      w.write_u16(f.nid_pucch_scrambling);
      w.write_u8(f.pre_dft_occ_idx);
      w.write_u8(f.pre_dft_occ_len);
      w.write_bool(f.add_dmrs_flag);
      w.write_u16(f.nid0_pucch_dmrs_scrambling);
      w.write_u8(f.m0_pucch_dmrs_cyclic_shift);
      serialize_enum_u8(w, f.sr_bit_len);
      serialize(w, f.csi_part1_bit_length);
      serialize(w, f.bit_len_harq);
      break;
    }
    default:
      break;
  }
}

void fapi_serial::deserialize(buffer_reader& r, fapi::ul_pucch_pdu& pdu)
{
  deserialize(r, pdu.rnti);
  pdu.handle = r.read_u32();
  deserialize(r, pdu.bwp);
  deserialize(r, pdu.scs);
  deserialize(r, pdu.cp);
  deserialize(r, pdu.prbs);
  deserialize(r, pdu.symbols);
  if (r.read_u8()) {
    pdu.second_hop_prb = r.read_u16();
  } else {
    pdu.second_hop_prb = std::nullopt;
  }
  deserialize_enum_u8(r, pdu.multi_slot_tx_indicator);

  uint8_t format_idx = r.read_u8();
  switch (format_idx) {
    case 1: {
      fapi::ul_pucch_pdu_format_0 f{};
      f.nid_pucch_hopping    = r.read_u16();
      f.initial_cyclic_shift = r.read_u16();
      f.sr_present           = r.read_bool();
      deserialize(r, f.bit_len_harq);
      pdu.format = f;
      break;
    }
    case 2: {
      fapi::ul_pucch_pdu_format_1 f{};
      f.nid_pucch_hopping     = r.read_u16();
      f.initial_cyclic_shift  = r.read_u16();
      f.time_domain_occ_index = r.read_u8();
      f.sr_present            = r.read_bool();
      deserialize(r, f.bit_len_harq);
      pdu.format = f;
      break;
    }
    case 3: {
      fapi::ul_pucch_pdu_format_2 f{};
      f.nid_pucch_scrambling       = r.read_u16();
      f.nid0_pucch_dmrs_scrambling = r.read_u16();
      deserialize_enum_u8(r, f.sr_bit_len);
      deserialize(r, f.csi_part1_bit_length);
      deserialize(r, f.bit_len_harq);
      pdu.format = f;
      break;
    }
    case 4: {
      fapi::ul_pucch_pdu_format_3 f{};
      f.pi2_bpsk                   = r.read_bool();
      f.nid_pucch_hopping          = r.read_u16();
      f.nid_pucch_scrambling       = r.read_u16();
      f.add_dmrs_flag              = r.read_bool();
      f.nid0_pucch_dmrs_scrambling = r.read_u16();
      f.m0_pucch_dmrs_cyclic_shift = r.read_u8();
      deserialize_enum_u8(r, f.sr_bit_len);
      deserialize(r, f.csi_part1_bit_length);
      deserialize(r, f.bit_len_harq);
      pdu.format = f;
      break;
    }
    case 5: {
      fapi::ul_pucch_pdu_format_4 f{};
      f.pi2_bpsk                   = r.read_bool();
      f.nid_pucch_hopping          = r.read_u16();
      f.nid_pucch_scrambling       = r.read_u16();
      f.pre_dft_occ_idx            = r.read_u8();
      f.pre_dft_occ_len            = r.read_u8();
      f.add_dmrs_flag              = r.read_bool();
      f.nid0_pucch_dmrs_scrambling = r.read_u16();
      f.m0_pucch_dmrs_cyclic_shift = r.read_u8();
      deserialize_enum_u8(r, f.sr_bit_len);
      deserialize(r, f.csi_part1_bit_length);
      deserialize(r, f.bit_len_harq);
      pdu.format = f;
      break;
    }
    default:
      pdu.format = std::monostate{};
      break;
  }
}


void fapi_serial::serialize(buffer_writer& w, const fapi::ul_srs_pdu& pdu)
{
  serialize(w, pdu.rnti);
  w.write_u32(pdu.handle);
  serialize(w, pdu.bwp);
  serialize(w, pdu.scs);
  serialize(w, pdu.cp);
  serialize_enum_u8(w, pdu.num_ant_ports);
  serialize(w, pdu.ofdm_symbols);
  serialize_enum_u8(w, pdu.num_repetitions);
  w.write_u8(pdu.time_start_position);
  w.write_u8(pdu.config_index);
  w.write_u16(pdu.sequence_id);
  w.write_u8(pdu.bandwidth_index);
  serialize_enum_u8(w, pdu.comb_size);
  w.write_u8(pdu.comb_offset);
  w.write_u8(pdu.cyclic_shift);
  w.write_u8(pdu.frequency_position);
  w.write_u16(pdu.frequency_shift);
  w.write_u8(pdu.frequency_hopping);
  serialize_enum_u8(w, pdu.group_or_sequence_hopping);
  serialize_enum_u8(w, pdu.resource_type);
  serialize_enum_u16(w, pdu.t_srs);
  w.write_u16(pdu.t_offset);
  w.write_bool(pdu.enable_normalized_iq_matrix_report);
  w.write_bool(pdu.enable_positioning_report);
}

void fapi_serial::deserialize(buffer_reader& r, fapi::ul_srs_pdu& pdu)
{
  deserialize(r, pdu.rnti);
  pdu.handle = r.read_u32();
  deserialize(r, pdu.bwp);
  deserialize(r, pdu.scs);
  deserialize(r, pdu.cp);
  deserialize_enum_u8(r, pdu.num_ant_ports);
  deserialize(r, pdu.ofdm_symbols);
  deserialize_enum_u8(r, pdu.num_repetitions);
  pdu.time_start_position = r.read_u8();
  pdu.config_index        = r.read_u8();
  pdu.sequence_id         = r.read_u16();
  pdu.bandwidth_index     = r.read_u8();
  deserialize_enum_u8(r, pdu.comb_size);
  pdu.comb_offset    = r.read_u8();
  pdu.cyclic_shift   = r.read_u8();
  pdu.frequency_position = r.read_u8();
  pdu.frequency_shift    = r.read_u16();
  pdu.frequency_hopping  = r.read_u8();
  deserialize_enum_u8(r, pdu.group_or_sequence_hopping);
  deserialize_enum_u8(r, pdu.resource_type);
  deserialize_enum_u16(r, pdu.t_srs);
  pdu.t_offset = r.read_u16();
  pdu.enable_normalized_iq_matrix_report = r.read_bool();
  pdu.enable_positioning_report          = r.read_bool();
}


void fapi_serial::serialize(buffer_writer& w, const fapi::ul_tti_request_pdu& pdu)
{
  uint8_t pdu_idx = static_cast<uint8_t>(pdu.pdu.index());
  w.write_u8(pdu_idx);
  switch (pdu_idx) {
    case 0:
      serialize(w, std::get<fapi::ul_prach_pdu>(pdu.pdu));
      break;
    case 1:
      serialize(w, std::get<fapi::ul_pusch_pdu>(pdu.pdu));
      break;
    case 2:
      serialize(w, std::get<fapi::ul_pucch_pdu>(pdu.pdu));
      break;
    default:
      serialize(w, std::get<fapi::ul_srs_pdu>(pdu.pdu));
      break;
  }
}

void fapi_serial::deserialize(buffer_reader& r, fapi::ul_tti_request_pdu& pdu)
{
  uint8_t pdu_idx = r.read_u8();
  switch (pdu_idx) {
    case 0: {
      fapi::ul_prach_pdu p{};
      deserialize(r, p);
      pdu.pdu = std::move(p);
      break;
    }
    case 1: {
      fapi::ul_pusch_pdu p{};
      deserialize(r, p);
      pdu.pdu = std::move(p);
      break;
    }
    case 2: {
      fapi::ul_pucch_pdu p{};
      deserialize(r, p);
      pdu.pdu = std::move(p);
      break;
    }
    default: {
      fapi::ul_srs_pdu p{};
      deserialize(r, p);
      pdu.pdu = std::move(p);
      break;
    }
  }
}


void fapi_serial::serialize(buffer_writer& w, const fapi::ul_tti_request& msg)
{
  serialize(w, msg.slot);
  uint16_t count = static_cast<uint16_t>(msg.pdus.size());
  w.write_u16(count);
  for (uint16_t i = 0; i < count; ++i) {
    serialize(w, msg.pdus[i]);
  }
}

void fapi_serial::deserialize(buffer_reader& r, fapi::ul_tti_request& msg)
{
  deserialize(r, msg.slot);
  uint16_t count = r.read_u16();
  msg.pdus.clear();
  for (uint16_t i = 0; i < count; ++i) {
    fapi::ul_tti_request_pdu pdu{};
    deserialize(r, pdu);
    msg.pdus.push_back(std::move(pdu));
  }
}
