# SPDX-FileCopyrightText: Copyright (C) 2021-2026 Software Radio Systems Limited
# SPDX-License-Identifier: BSD-3-Clause-Open-MPI
# Portions of this file may implement 3GPP specifications, which may be subject to additional licensing requirements.

# FAPI split (split 6 carried over xSM shared memory): O-DU high and O-DU low
# run as separate processes. This directory is only added by apps/CMakeLists.txt
# when DU_SPLIT_TYPE=SPLIT_FAPI, which is the same condition that enables xSM -
# so nothing here needs an ENABLE_XSM_FAPI_SPLIT guard.

# add_definitions() is directory-scoped, so this must be repeated here exactly as
# apps/du and apps/du_low do it: du.cpp and du_low_main.cpp both guard their DPDK
# EAL setup on DPDK_FOUND, and without it odu_low aborts at startup with
# "requires DPDK_FOUND" even though cmake did find DPDK.
if (DPDK_FOUND)
    add_definitions(-DDPDK_FOUND)
endif (DPDK_FOUND)

add_library(fapi_xsm_transport STATIC fapi_xsm_transport.cpp)
target_include_directories(fapi_xsm_transport PUBLIC ${CMAKE_SOURCE_DIR} ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(fapi_xsm_transport PUBLIC ocudu_fapi_stats ocudu_xsm_context)

# --- odu_high: L2 (O-DU High). Same main as the monolithic DU, split-6 unit. ---
add_executable(odu_high ${CMAKE_SOURCE_DIR}/apps/du/du.cpp)
add_backward(odu_high)
target_include_directories(odu_high PRIVATE ${CMAKE_SOURCE_DIR} ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(odu_high PRIVATE
        odu_base
        ocudu_flexible_o_du_split_6
        fapi_xsm_transport)
notify_binary_target(odu_high)

# --- odu_low: L1 (O-DU Low). Its own main, distinct from apps/du_low. ---
add_executable(odu_low_fapi du_low_main.cpp)
add_backward(odu_low_fapi)
target_include_directories(odu_low_fapi PRIVATE ${CMAKE_SOURCE_DIR} ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(odu_low_fapi PRIVATE
        odu_low_base
        ocudu_flexible_o_du_low_split_6
        fapi_xsm_transport)
set_target_properties(odu_low_fapi PROPERTIES
        RUNTIME_OUTPUT_NAME "odu_low")
notify_binary_target(odu_low_fapi)
