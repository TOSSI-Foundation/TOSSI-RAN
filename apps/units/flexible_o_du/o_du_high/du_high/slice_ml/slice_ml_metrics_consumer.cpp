// SPDX-FileCopyrightText: Copyright (C) 2021-2026 Software Radio Systems Limited
// SPDX-FileCopyrightText: 2026 TOSSI Foundation
// SPDX-License-Identifier: BSD-3-Clause-Open-MPI

#include "slice_ml_metrics_consumer.h"
#include "../metrics/du_metrics.h"

using namespace ocudu;

slice_ml_controller& du_metrics_consumer_slice_ml::controller_for(pci_t pci)
{
  auto it = controllers.find(pci);
  if (it == controllers.end()) {
    auto ctrl = std::make_unique<slice_ml_controller>(cfg, plmn, embb_sst, embb_sd, urllc_sst, urllc_sd);
    if (configurator != nullptr) {
      ctrl->set_configurator(*configurator);
    }
    it = controllers.emplace(pci, std::move(ctrl)).first;
  }
  return *it->second;
}

void du_metrics_consumer_slice_ml::handle_metric(const app_services::metrics_set& metric)
{
  const odu::du_metrics_report& report = static_cast<const du_metrics_impl&>(metric).get_report();

  if (!report.mac) {
    return;
  }

  for (const scheduler_cell_metrics& cell : report.mac->sched.cells) {
    controller_for(cell.pci).handle_report(cell);
  }
}
