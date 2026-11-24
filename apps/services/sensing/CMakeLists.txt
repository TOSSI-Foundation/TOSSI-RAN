# SPDX-FileCopyrightText: 2026 TOSSI Foundation
# SPDX-License-Identifier: Apache-2.0

set(SOURCES
        sensing_appconfig_cli11_schema.cpp
        sensing_service.cpp)

add_library(ocudu_sensing_app_service STATIC ${SOURCES})
target_include_directories(ocudu_sensing_app_service PRIVATE ${CMAKE_SOURCE_DIR})
target_link_libraries(ocudu_sensing_app_service PRIVATE ocudu_lower_phy ${CMAKE_DL_LIBS})
