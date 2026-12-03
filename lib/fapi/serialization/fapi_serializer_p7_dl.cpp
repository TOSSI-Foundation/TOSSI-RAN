// SPDX-FileCopyrightText: 2026 TOSSI Foundation
// SPDX-License-Identifier: Apache-2.0

#include "fapi_serializer_p7_dl.h"
#include "ocudu/ran/pdcch/pdcch_context.h"
#include "ocudu/ran/pdcch/search_space.h"
#include "ocudu/ran/pdsch/pdsch_context.h"

using namespace ocudu;
using namespace ocudu::fapi_serial;


void fapi_serial::serialize(buffer_writer& w, const pdcch_context& ctx)
{
  w.write_u8(static_cast<uint8_t>(ctx.get_ss_id()));
  const char* fmt = ctx.get_dci_format();
  if (fmt != nullptr) {
    uint16_t len = static_cast<uint16_t>(std::strlen(fmt));
    w.write_u16(len);
    w.write_bytes(fmt, len);
  } else {
    w.write_u16(0);
  }
  const auto& hft = ctx.get_harq_feedback_timing();
  if (hft.has_value()) {
    w.write_u8(1);
    w.write_u32(hft.value());
  } else {
    w.write_u8(0);
  }
}

void fapi_serial::deserialize(buffer_reader& r, pdcch_context& ctx)
{
  search_space_id ss_id = static_cast<search_space_id>(r.read_u8());
  uint16_t        fmt_len = r.read_u16();

  if (fmt_len > 0) {
    r.skip(fmt_len);
  }
  std::optional<unsigned> harq_feedback_timing;
  uint8_t                 has_hft = r.read_u8();
  if (has_hft) {
    harq_feedback_timing = r.read_u32();
  }
  ctx = pdcch_context(ss_id, nullptr, harq_feedback_timing);
}


void fapi_serial::serialize(buffer_writer& w, const pdsch_context& ctx)
{
  serialize(w, ctx.get_h_id());
  w.write_u32(ctx.get_k1());
  w.write_u32(ctx.get_nof_retxs());
}

void fapi_serial::deserialize(buffer_reader& r, pdsch_context& ctx)
{
  harq_id_t h_id;
  deserialize(r, h_id);
  unsigned k1        = r.read_u32();
  unsigned nof_retxs = r.read_u32();
  ctx = pdsch_context(h_id, k1, nof_retxs);
}


void fapi_serial::serialize(buffer_writer& w, const fapi::tx_precoding_and_beamforming_pdu& pdu)
{
  w.write_u16(pdu.prg_size);

  uint8_t precoding_idx = static_cast<uint8_t>(pdu.prg.precoding.index());
  w.write_u8(precoding_idx);
  if (precoding_idx == 1) {
    w.write_u16(std::get<fapi::precoding_matrix_index>(pdu.prg.precoding));
  } else if (precoding_idx == 2) {
    const auto&    m          = std::get<precoding_weight_matrix>(pdu.prg.precoding);
    const unsigned nof_layers = m.get_nof_layers();
    const unsigned nof_ports  = m.get_nof_ports();
    w.write_u32(nof_layers);
    w.write_u32(nof_ports);
    for (unsigned l = 0; l != nof_layers; ++l) {
      for (unsigned p = 0; p != nof_ports; ++p) {
        cf_t c = m.get_coefficient(l, p);
        w.write_float(c.real());
        w.write_float(c.imag());
      }
    }
  }

  uint16_t nof_beams = static_cast<uint16_t>(pdu.prg.beams.size());
  w.write_u16(nof_beams);
  for (uint16_t i = 0; i < nof_beams; ++i) {
    w.write_u16(static_cast<uint16_t>(pdu.prg.beams[i]));
  }
}

void fapi_serial::deserialize(buffer_reader& r, fapi::tx_precoding_and_beamforming_pdu& pdu)
{
  pdu.prg_size = r.read_u16();

  uint8_t precoding_idx = r.read_u8();
  if (precoding_idx == 1) {
    pdu.prg.precoding = static_cast<fapi::precoding_matrix_index>(r.read_u16());
  } else if (precoding_idx == 2) {
    unsigned nof_layers = r.read_u32();
    unsigned nof_ports  = r.read_u32();
    std::vector<cf_t> coeffs(static_cast<size_t>(nof_layers) * nof_ports);
    for (auto& c : coeffs) {
      float re = r.read_float();
      float im = r.read_float();
      c        = cf_t(re, im);
    }
    pdu.prg.precoding = precoding_weight_matrix(span<const cf_t>(coeffs.data(), coeffs.size()), nof_layers, nof_ports);
  } else {
    pdu.prg.precoding = std::monostate{};
  }

  uint16_t nof_beams = r.read_u16();
  pdu.prg.beams.clear();
  for (uint16_t i = 0; i < nof_beams; ++i) {
    pdu.prg.beams.push_back(static_cast<beam_identifier>(r.read_u16()));
  }
}


void fapi_serial::serialize(buffer_writer& w, const fapi::dl_dci_pdu& pdu)
{
  serialize(w, pdu.rnti);
  w.write_u16(pdu.nid_pdcch_data);
  w.write_u16(pdu.nid_pdcch_dmrs);
  w.write_u16(pdu.nrnti_pdcch_data);
  w.write_u8(pdu.cce_index);
  serialize_enum_u8(w, pdu.dci_aggregation_level);
  serialize(w, pdu.precoding_and_beamforming);

  uint8_t power_idx = static_cast<uint8_t>(pdu.power_config.index());
  w.write_u8(power_idx);
  if (power_idx == 0) {
    const auto& nr = std::get<fapi::dl_dci_pdu::power_profile_nr>(pdu.power_config);
    w.write_i8(nr.power_control_offset_ss_db);
  } else {
    const auto& sss = std::get<fapi::dl_dci_pdu::power_profile_sss>(pdu.power_config);
    w.write_float(sss.dmrs_power_offset_db);
    w.write_float(sss.data_power_offset_db);
  }

  serialize(w, pdu.payload);

  if (pdu.context.has_value()) {
    w.write_u8(1);
    serialize(w, pdu.context.value());
  } else {
    w.write_u8(0);
  }
}

void fapi_serial::deserialize(buffer_reader& r, fapi::dl_dci_pdu& pdu)
{
  deserialize(r, pdu.rnti);
  pdu.nid_pdcch_data  = r.read_u16();
  pdu.nid_pdcch_dmrs  = r.read_u16();
  pdu.nrnti_pdcch_data = r.read_u16();
  pdu.cce_index       = r.read_u8();
  deserialize_enum_u8(r, pdu.dci_aggregation_level);
  deserialize(r, pdu.precoding_and_beamforming);

  uint8_t power_idx = r.read_u8();
  if (power_idx == 0) {
    fapi::dl_dci_pdu::power_profile_nr nr;
    nr.power_control_offset_ss_db = r.read_i8();
    pdu.power_config = nr;
  } else {
    fapi::dl_dci_pdu::power_profile_sss sss;
    sss.dmrs_power_offset_db = r.read_float();
    sss.data_power_offset_db = r.read_float();
    pdu.power_config = sss;
  }

  deserialize(r, pdu.payload);

  uint8_t has_ctx = r.read_u8();
  if (has_ctx) {
    pdcch_context ctx;
    deserialize(r, ctx);
    pdu.context = std::move(ctx);
  } else {
    pdu.context = std::nullopt;
  }
}


void fapi_serial::serialize(buffer_writer& w, const fapi::dl_pdcch_pdu& pdu)
{
  serialize(w, pdu.coreset_bwp);
  serialize(w, pdu.scs);
  serialize(w, pdu.cp);
  serialize(w, pdu.symbols);
  serialize(w, pdu.freq_domain_resource);

  uint8_t mapping_idx = static_cast<uint8_t>(pdu.mapping.index());
  w.write_u8(mapping_idx);
  if (mapping_idx == 0) {
    const auto& m = std::get<fapi::dl_pdcch_pdu::mapping_coreset_0>(pdu.mapping);
    w.write_u8(m.interleaved.reg_bundle_sz);
    w.write_u8(m.interleaved.interleaver_sz);
    w.write_u16(m.interleaved.shift_index);
  } else if (mapping_idx == 1) {
    const auto& m = std::get<fapi::dl_pdcch_pdu::mapping_interleaved>(pdu.mapping);
    w.write_u8(m.interleaved.reg_bundle_sz);
    w.write_u8(m.interleaved.interleaver_sz);
    w.write_u16(m.interleaved.shift_index);
  } else {
    const auto& m = std::get<fapi::dl_pdcch_pdu::mapping_non_interleaved>(pdu.mapping);
    w.write_u8(m.reg_bundle_sz);
  }

  serialize_enum_u8(w, pdu.precoder_granularity);
  serialize(w, pdu.dl_dci);
}

void fapi_serial::deserialize(buffer_reader& r, fapi::dl_pdcch_pdu& pdu)
{
  deserialize(r, pdu.coreset_bwp);
  deserialize(r, pdu.scs);
  deserialize(r, pdu.cp);
  deserialize(r, pdu.symbols);
  deserialize(r, pdu.freq_domain_resource);

  uint8_t mapping_idx = r.read_u8();
  if (mapping_idx == 0) {
    fapi::dl_pdcch_pdu::mapping_coreset_0 m;
    m.interleaved.reg_bundle_sz  = r.read_u8();
    m.interleaved.interleaver_sz = r.read_u8();
    m.interleaved.shift_index    = r.read_u16();
    pdu.mapping = m;
  } else if (mapping_idx == 1) {
    fapi::dl_pdcch_pdu::mapping_interleaved m;
    m.interleaved.reg_bundle_sz  = r.read_u8();
    m.interleaved.interleaver_sz = r.read_u8();
    m.interleaved.shift_index    = r.read_u16();
    pdu.mapping = m;
  } else {
    fapi::dl_pdcch_pdu::mapping_non_interleaved m;
    m.reg_bundle_sz = r.read_u8();
    pdu.mapping = m;
  }

  deserialize_enum_u8(r, pdu.precoder_granularity);
  deserialize(r, pdu.dl_dci);
}


void fapi_serial::serialize(buffer_writer& w, const fapi::dl_pdsch_codeword& cw)
{
  serialize_enum_u8(w, cw.qam_mod_order);
  w.write_u8(cw.mcs_index.value());
  serialize_enum_u8(w, cw.mcs_table);
  w.write_u8(cw.rv_index);
  serialize(w, cw.tb_size);
}

void fapi_serial::deserialize(buffer_reader& r, fapi::dl_pdsch_codeword& cw)
{
  deserialize_enum_u8(r, cw.qam_mod_order);
  cw.mcs_index = sch_mcs_index(r.read_u8());
  deserialize_enum_u8(r, cw.mcs_table);
  cw.rv_index = r.read_u8();
  deserialize(r, cw.tb_size);
}


void fapi_serial::serialize(buffer_writer& w, const fapi::dl_pdsch_pdu& pdu)
{
  serialize(w, pdu.rnti);
  serialize(w, pdu.bwp);
  serialize(w, pdu.scs);
  serialize(w, pdu.cp);
  uint16_t nof_cws = static_cast<uint16_t>(pdu.cws.size());
  w.write_u16(nof_cws);
  for (uint16_t i = 0; i < nof_cws; ++i) {
    serialize(w, pdu.cws[i]);
  }
  w.write_u16(pdu.nid_pdsch);
  w.write_u8(pdu.num_layers);
  serialize_enum_u8(w, pdu.ref_point);
  serialize(w, pdu.dl_dmrs_symb_pos);
  w.write_u16(pdu.pdsch_dmrs_scrambling_id);
  serialize_enum_u8(w, pdu.dmrs_type);
  w.write_u8(pdu.nscid);
  w.write_u8(pdu.num_dmrs_cdm_grps_no_data);
  serialize(w, pdu.dmrs_ports);
  serialize(w, pdu.resource_alloc.vrbs);
  serialize_enum_u8(w, pdu.vrb_to_prb_mapping);
  serialize(w, pdu.symbols);

  uint8_t power_idx = static_cast<uint8_t>(pdu.power_config.index());
  w.write_u8(power_idx);
  if (power_idx == 0) {
    const auto& nr = std::get<fapi::dl_pdsch_pdu::power_profile_nr>(pdu.power_config);
    w.write_i32(nr.pwr_control_offset_db);
    serialize_enum_u8(w, nr.pwr_control_offset_ss);
  } else {
    const auto& sss = std::get<fapi::dl_pdsch_pdu::power_profile_sss>(pdu.power_config);
    w.write_float(sss.dmrs_pwr_offset_db);
    w.write_float(sss.data_pwr_offset_db);
  }

  serialize(w, pdu.precoding_and_beamforming);
  serialize(w, pdu.tb_size_lbrm);
  serialize_enum_u8(w, pdu.ldpc_base_graph);
  w.write_u16(pdu.nof_csi_pdus_for_rm);

  uint8_t mapping_idx = static_cast<uint8_t>(pdu.mapping.index());
  w.write_u8(mapping_idx);
  if (mapping_idx == 0) {
    const auto& m = std::get<fapi::dl_pdsch_pdu::non_interleaved_common_ss>(pdu.mapping);
    w.write_u32(m.N_start_coreset);
  } else if (mapping_idx == 1) {
    // non_interleaved_other: no fields.
  } else if (mapping_idx == 2) {
    const auto& m = std::get<fapi::dl_pdsch_pdu::interleaved_common_type0_coreset0>(pdu.mapping);
    w.write_u32(m.N_start_coreset);
    w.write_u32(m.N_bwp_init_size);
  } else if (mapping_idx == 3) {
    const auto& m = std::get<fapi::dl_pdsch_pdu::interleaved_common_any_coreset0_present>(pdu.mapping);
    w.write_u32(m.N_start_coreset);
    w.write_u32(m.N_bwp_init_size);
  } else {
    // interleaved_other: no fields.
  }

  if (pdu.context.has_value()) {
    w.write_u8(1);
    serialize(w, pdu.context.value());
  } else {
    w.write_u8(0);
  }
}

void fapi_serial::deserialize(buffer_reader& r, fapi::dl_pdsch_pdu& pdu)
{
  deserialize(r, pdu.rnti);
  deserialize(r, pdu.bwp);
  deserialize(r, pdu.scs);
  deserialize(r, pdu.cp);
  uint16_t nof_cws = r.read_u16();
  pdu.cws.clear();
  for (uint16_t i = 0; i < nof_cws; ++i) {
    fapi::dl_pdsch_codeword cw{};
    deserialize(r, cw);
    pdu.cws.push_back(std::move(cw));
  }
  pdu.nid_pdsch = r.read_u16();
  pdu.num_layers = r.read_u8();
  deserialize_enum_u8(r, pdu.ref_point);
  deserialize(r, pdu.dl_dmrs_symb_pos);
  pdu.pdsch_dmrs_scrambling_id = r.read_u16();
  deserialize_enum_u8(r, pdu.dmrs_type);
  pdu.nscid = r.read_u8();
  pdu.num_dmrs_cdm_grps_no_data = r.read_u8();
  deserialize(r, pdu.dmrs_ports);
  deserialize(r, pdu.resource_alloc.vrbs);
  deserialize_enum_u8(r, pdu.vrb_to_prb_mapping);
  deserialize(r, pdu.symbols);

  uint8_t power_idx = r.read_u8();
  if (power_idx == 0) {
    fapi::dl_pdsch_pdu::power_profile_nr nr;
    nr.pwr_control_offset_db = r.read_i32();
    deserialize_enum_u8(r, nr.pwr_control_offset_ss);
    pdu.power_config = nr;
  } else {
    fapi::dl_pdsch_pdu::power_profile_sss sss;
    sss.dmrs_pwr_offset_db = r.read_float();
    sss.data_pwr_offset_db = r.read_float();
    pdu.power_config = sss;
  }

  deserialize(r, pdu.precoding_and_beamforming);
  deserialize(r, pdu.tb_size_lbrm);
  deserialize_enum_u8(r, pdu.ldpc_base_graph);
  pdu.nof_csi_pdus_for_rm = r.read_u16();

  uint8_t mapping_idx = r.read_u8();
  if (mapping_idx == 0) {
    fapi::dl_pdsch_pdu::non_interleaved_common_ss m;
    m.N_start_coreset = r.read_u32();
    pdu.mapping = m;
  } else if (mapping_idx == 1) {
    pdu.mapping = fapi::dl_pdsch_pdu::non_interleaved_other{};
  } else if (mapping_idx == 2) {
    fapi::dl_pdsch_pdu::interleaved_common_type0_coreset0 m;
    m.N_start_coreset  = r.read_u32();
    m.N_bwp_init_size  = r.read_u32();
    pdu.mapping = m;
  } else if (mapping_idx == 3) {
    fapi::dl_pdsch_pdu::interleaved_common_any_coreset0_present m;
    m.N_start_coreset  = r.read_u32();
    m.N_bwp_init_size  = r.read_u32();
    pdu.mapping = m;
  } else {
    pdu.mapping = fapi::dl_pdsch_pdu::interleaved_other{};
  }

  uint8_t has_ctx = r.read_u8();
  if (has_ctx) {
    pdsch_context ctx;
    deserialize(r, ctx);
    pdu.context = std::move(ctx);
  } else {
    pdu.context = std::nullopt;
  }
}


void fapi_serial::serialize(buffer_writer& w, const fapi::dl_csi_rs_pdu& pdu)
{
  serialize(w, pdu.scs);
  serialize(w, pdu.cp);
  serialize(w, pdu.crbs);
  serialize_enum_u8(w, pdu.type);
  w.write_u8(pdu.row);
  serialize(w, pdu.freq_domain);
  w.write_u8(pdu.symb_L0);
  w.write_u8(pdu.symb_L1);
  serialize_enum_u8(w, pdu.cdm_type);
  serialize_enum_u8(w, pdu.freq_density);
  w.write_u16(pdu.scramb_id);

  uint8_t power_idx = static_cast<uint8_t>(pdu.power_config.index());
  w.write_u8(power_idx);
  if (power_idx == 0) {
    const auto& nr = std::get<fapi::dl_csi_rs_pdu::power_profile_nr>(pdu.power_config);
    w.write_i32(nr.pwr_control_offset_db);
    serialize_enum_u8(w, nr.pwr_control_offset_ss);
  } else {
    const auto& sss = std::get<fapi::dl_csi_rs_pdu::power_profile_sss>(pdu.power_config);
    w.write_float(sss.pwr_offset_db);
  }

  serialize(w, pdu.bwp);
}

void fapi_serial::deserialize(buffer_reader& r, fapi::dl_csi_rs_pdu& pdu)
{
  deserialize(r, pdu.scs);
  deserialize(r, pdu.cp);
  deserialize(r, pdu.crbs);
  deserialize_enum_u8(r, pdu.type);
  pdu.row = r.read_u8();
  deserialize(r, pdu.freq_domain);
  pdu.symb_L0 = r.read_u8();
  pdu.symb_L1 = r.read_u8();
  deserialize_enum_u8(r, pdu.cdm_type);
  deserialize_enum_u8(r, pdu.freq_density);
  pdu.scramb_id = r.read_u16();

  uint8_t power_idx = r.read_u8();
  if (power_idx == 0) {
    fapi::dl_csi_rs_pdu::power_profile_nr nr;
    nr.pwr_control_offset_db = r.read_i32();
    deserialize_enum_u8(r, nr.pwr_control_offset_ss);
    pdu.power_config = nr;
  } else {
    fapi::dl_csi_rs_pdu::power_profile_sss sss;
    sss.pwr_offset_db = r.read_float();
    pdu.power_config = sss;
  }

  deserialize(r, pdu.bwp);
}


void fapi_serial::serialize(buffer_writer& w, const fapi::dl_ssb_pdu& pdu)
{
  w.write_u16(pdu.phys_cell_id);

  uint8_t power_idx = static_cast<uint8_t>(pdu.power_config.index());
  w.write_u8(power_idx);
  if (power_idx == 0) {
    const auto& nr = std::get<fapi::dl_ssb_pdu::power_profile_nr>(pdu.power_config);
    serialize_enum_u8(w, nr.beta_pss);
  } else {
    const auto& sss = std::get<fapi::dl_ssb_pdu::power_profile_sss>(pdu.power_config);
    w.write_float(sss.beta_pss_db);
  }

  w.write_u8(pdu.ssb_block_index.value());
  w.write_u8(pdu.subcarrier_offset.value());
  w.write_u16(pdu.ssb_offset_pointA.value());
  w.write_u32(pdu.bch_payload);
  serialize_enum_u8(w, pdu.case_type);
  serialize(w, pdu.scs);
  w.write_u8(pdu.L_max);
  serialize(w, pdu.precoding_and_beamforming);
}

void fapi_serial::deserialize(buffer_reader& r, fapi::dl_ssb_pdu& pdu)
{
  pdu.phys_cell_id = r.read_u16();

  uint8_t power_idx = r.read_u8();
  if (power_idx == 0) {
    fapi::dl_ssb_pdu::power_profile_nr nr;
    deserialize_enum_u8(r, nr.beta_pss);
    pdu.power_config = nr;
  } else {
    fapi::dl_ssb_pdu::power_profile_sss sss;
    sss.beta_pss_db = r.read_float();
    pdu.power_config = sss;
  }

  pdu.ssb_block_index   = ssb_id_t(r.read_u8());
  pdu.subcarrier_offset = ssb_subcarrier_offset(r.read_u8());
  pdu.ssb_offset_pointA = ssb_offset_to_pointA(r.read_u16());
  pdu.bch_payload       = r.read_u32();
  deserialize_enum_u8(r, pdu.case_type);
  deserialize(r, pdu.scs);
  pdu.L_max = r.read_u8();
  deserialize(r, pdu.precoding_and_beamforming);
}


void fapi_serial::serialize(buffer_writer& w, const fapi::dl_prs_pdu& pdu)
{
  serialize(w, pdu.scs);
  serialize(w, pdu.cp);
  w.write_u16(pdu.nid_prs);
  serialize_enum_u8(w, pdu.comb_size);
  w.write_u8(pdu.comb_offset);
  serialize_enum_u8(w, pdu.num_symbols);
  w.write_u8(pdu.first_symbol);
  serialize(w, pdu.crbs);
  serialize_optional(w, pdu.prs_power_offset_db);
  serialize(w, pdu.precoding_and_beamforming);
}

void fapi_serial::deserialize(buffer_reader& r, fapi::dl_prs_pdu& pdu)
{
  deserialize(r, pdu.scs);
  deserialize(r, pdu.cp);
  pdu.nid_prs = r.read_u16();
  deserialize_enum_u8(r, pdu.comb_size);
  pdu.comb_offset = r.read_u8();
  deserialize_enum_u8(r, pdu.num_symbols);
  pdu.first_symbol = r.read_u8();
  deserialize(r, pdu.crbs);
  deserialize_optional(r, pdu.prs_power_offset_db);
  deserialize(r, pdu.precoding_and_beamforming);
}


void fapi_serial::serialize(buffer_writer& w, const fapi::dl_tti_request_pdu& pdu)
{
  uint8_t pdu_idx = static_cast<uint8_t>(pdu.pdu.index());
  w.write_u8(pdu_idx);
  switch (pdu_idx) {
    case 0:
      serialize(w, std::get<fapi::dl_pdcch_pdu>(pdu.pdu));
      break;
    case 1:
      serialize(w, std::get<fapi::dl_pdsch_pdu>(pdu.pdu));
      break;
    case 2:
      serialize(w, std::get<fapi::dl_csi_rs_pdu>(pdu.pdu));
      break;
    case 3:
      serialize(w, std::get<fapi::dl_ssb_pdu>(pdu.pdu));
      break;
    default:
      serialize(w, std::get<fapi::dl_prs_pdu>(pdu.pdu));
      break;
  }
}

void fapi_serial::deserialize(buffer_reader& r, fapi::dl_tti_request_pdu& pdu)
{
  uint8_t pdu_idx = r.read_u8();
  switch (pdu_idx) {
    case 0: {
      fapi::dl_pdcch_pdu p{};
      deserialize(r, p);
      pdu.pdu = std::move(p);
      break;
    }
    case 1: {
      fapi::dl_pdsch_pdu p{};
      deserialize(r, p);
      pdu.pdu = std::move(p);
      break;
    }
    case 2: {
      fapi::dl_csi_rs_pdu p{};
      deserialize(r, p);
      pdu.pdu = std::move(p);
      break;
    }
    case 3: {
      fapi::dl_ssb_pdu p{};
      deserialize(r, p);
      pdu.pdu = std::move(p);
      break;
    }
    default: {
      fapi::dl_prs_pdu p{};
      deserialize(r, p);
      pdu.pdu = std::move(p);
      break;
    }
  }
}


void fapi_serial::serialize(buffer_writer& w, const fapi::dl_tti_request& msg)
{
  serialize(w, msg.slot);
  uint16_t count = static_cast<uint16_t>(msg.pdus.size());
  w.write_u16(count);
  for (uint16_t i = 0; i < count; ++i) {
    serialize(w, msg.pdus[i]);
  }
}

void fapi_serial::deserialize(buffer_reader& r, fapi::dl_tti_request& msg)
{
  deserialize(r, msg.slot);
  uint16_t count = r.read_u16();
  msg.pdus.clear();
  for (uint16_t i = 0; i < count; ++i) {
    fapi::dl_tti_request_pdu pdu{};
    deserialize(r, pdu);
    msg.pdus.push_back(std::move(pdu));
  }
}


void fapi_serial::serialize(buffer_writer& w, const fapi::tx_data_req_pdu& pdu)
{
  w.write_u16(pdu.pdu_index);
  w.write_u8(pdu.cw_index);
  serialize_shared_transport_block(w, pdu.pdu);
}

void fapi_serial::deserialize(buffer_reader& r, fapi::tx_data_req_pdu& pdu, std::vector<uint8_t>& tb_storage)
{
  pdu.pdu_index = r.read_u16();
  pdu.cw_index  = r.read_u8();
  uint32_t size = r.read_u32();
  tb_storage.resize(size);
  if (size > 0) {
    r.read_bytes(tb_storage.data(), size);
  }
  pdu.pdu = shared_transport_block(span<const uint8_t>(tb_storage.data(), tb_storage.size()));
}


void fapi_serial::serialize(buffer_writer& w, const fapi::tx_data_request& msg)
{
  serialize(w, msg.slot);
  uint16_t count = static_cast<uint16_t>(msg.pdus.size());
  w.write_u16(count);
  for (uint16_t i = 0; i < count; ++i) {
    serialize(w, msg.pdus[i]);
  }
}

void fapi_serial::deserialize(buffer_reader& r, fapi::tx_data_request& msg,
                              std::vector<std::vector<uint8_t>>& tb_storages)
{
  deserialize(r, msg.slot);
  uint16_t count = r.read_u16();
  msg.pdus.clear();
  tb_storages.resize(count);
  for (uint16_t i = 0; i < count; ++i) {
    fapi::tx_data_req_pdu pdu{};
    deserialize(r, pdu, tb_storages[i]);
    msg.pdus.push_back(std::move(pdu));
  }
}


void fapi_serial::serialize(buffer_writer& w, const fapi::ul_dci_pdu& pdu)
{
  serialize(w, pdu.pdu);
}

void fapi_serial::deserialize(buffer_reader& r, fapi::ul_dci_pdu& pdu)
{
  deserialize(r, pdu.pdu);
}


void fapi_serial::serialize(buffer_writer& w, const fapi::ul_dci_request& msg)
{
  serialize(w, msg.slot);
  uint16_t count = static_cast<uint16_t>(msg.pdus.size());
  w.write_u16(count);
  for (uint16_t i = 0; i < count; ++i) {
    serialize(w, msg.pdus[i]);
  }
}

void fapi_serial::deserialize(buffer_reader& r, fapi::ul_dci_request& msg)
{
  deserialize(r, msg.slot);
  uint16_t count = r.read_u16();
  msg.pdus.clear();
  for (uint16_t i = 0; i < count; ++i) {
    fapi::ul_dci_pdu pdu{};
    deserialize(r, pdu);
    msg.pdus.push_back(std::move(pdu));
  }
}
