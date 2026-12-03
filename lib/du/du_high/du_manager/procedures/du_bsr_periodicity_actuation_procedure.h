// SPDX-FileCopyrightText: 2026 TOSSI Foundation
// SPDX-License-Identifier: Apache-2.0

#pragma once

#include "../du_ue/du_ue_manager_repository.h"
#include "ocudu/du/du_high/du_manager/du_manager_params.h"
#include "ocudu/support/async/async_task.h"

namespace ocudu {
namespace odu {

async_task<void> start_bsr_periodicity_actuation(du_ue_index_t             ue_index,
                                                 unsigned                  recommended_periodic_bsr_timer_sf,
                                                 du_ue_manager_repository& ue_mng,
                                                 const du_manager_params&  du_params);

}
}
