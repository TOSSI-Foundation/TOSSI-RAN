// SPDX-FileCopyrightText: 2026 TOSSI Foundation
// SPDX-License-Identifier: Apache-2.0

#pragma once
namespace ocudu {
namespace slice_ml {

inline constexpr unsigned ACTOR_SEED_N_IN      = 23;
inline constexpr unsigned ACTOR_SEED_D_HIDDEN  = 16;
inline constexpr unsigned ACTOR_SEED_D_FC      = 32;
inline constexpr unsigned ACTOR_SEED_N_ACTIONS = 19;

inline constexpr double ACTOR_SEED_FEAT_MEAN[23] = {0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0,
                                                    0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0,
                                                    0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0};
inline constexpr double ACTOR_SEED_FEAT_SCALE[23] = {1.0, 1.0, 1.0, 1.0, 1.0, 1.0, 1.0, 1.0,
                                                     1.0, 1.0, 1.0, 1.0, 1.0, 1.0, 1.0, 1.0,
                                                     1.0, 1.0, 1.0, 1.0, 1.0, 1.0, 1.0};

inline constexpr double ACTOR_SEED_B_OUT[19] = {0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0,
                                                0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0};

}
}
