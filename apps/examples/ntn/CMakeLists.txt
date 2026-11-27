# SPDX-FileCopyrightText: Copyright (C) 2021-2026 Software Radio Systems Limited
# SPDX-License-Identifier: BSD-3-Clause-Open-MPI
# Portions of this file may implement 3GPP specifications, which may be subject to additional licensing requirements.


add_executable(ntn_link_delay ntn_link_delay.cpp)
target_include_directories(ntn_link_delay PRIVATE ${CMAKE_SOURCE_DIR})
target_link_libraries(ntn_link_delay ocudu_ntn_app_helpers ocudu_ntn_lib ocudulog ocudu_support)

if (BUILD_TESTING)
    add_test(ntn_link_delay_self_test ntn_link_delay --self_test)
endif ()
