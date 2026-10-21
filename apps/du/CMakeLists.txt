# SPDX-FileCopyrightText: Copyright (C) 2021-2026 Software Radio Systems Limited
# SPDX-License-Identifier: BSD-3-Clause-Open-MPI
# Portions of this file may implement 3GPP specifications, which may be subject to additional licensing requirements.

set(SOURCES
        adapters/f1c_test_mode_adapter.cpp
        du_appconfig_cli11_schema.cpp
        du_appconfig_validators.cpp
        du_appconfig_translators.cpp
        du_appconfig_yaml_writer.cpp)


add_library(odu_base STATIC ${SOURCES})
target_link_libraries(odu_base PRIVATE
        ocudu_app_helpers
        ocudu_config_app_helpers
        ocudu_app_services
        ocudu_f1u_du_split_connector
        ocudu_cu_cp
        ocudu_e2
        e2ap_asn1
        ocudu_pcap
        ocudu_support
        ocudu_yaml_util
        ocudu_versioning
        ocudu_f1c_gateway)

if (DPDK_FOUND)
    add_definitions(-DDPDK_FOUND)
    target_link_libraries(odu_base PRIVATE hal_dpdk)
endif (DPDK_FOUND)

target_include_directories(odu_base PRIVATE ${CMAKE_SOURCE_DIR} ${CMAKE_SOURCE_DIR}/external)

# FAPI message-stats recorder. Every DU/gNB binary needs these symbols because
# apps/units/flexible_o_du/split_helpers records FAPI stats unconditionally.
# It has no xSM and no DPDK dependency - only the xSM transport in
# apps/fapi_split does, which is why the two are separate libraries.
add_library(ocudu_fapi_stats STATIC
        fapi_stats.cpp
        fapi_stats_serializers.cpp)
target_include_directories(ocudu_fapi_stats PUBLIC ${CMAKE_SOURCE_DIR} ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(ocudu_fapi_stats PUBLIC ocudu_fapi_serialization)

# The FAPI split builds odu_high/odu_low out of apps/fapi_split instead; none of
# the monolithic DU binaries below belong to it.
if (DU_SPLIT_TYPE STREQUAL "SPLIT_FAPI")
    return()
endif ()

# Default DU target with dynamic split.

add_executable(odu du.cpp)
add_backward(odu)
target_include_directories(odu PRIVATE ${CMAKE_SOURCE_DIR})
install(TARGETS odu RUNTIME)
target_link_libraries(odu PRIVATE odu_base ocudu_flexible_o_du_split_dynamic ocudu_fapi_stats)
notify_binary_target(odu)


# Add the targets for the rest of the splits. The one named by DU_SPLIT_TYPE is
# built by default; the others stay opt-in via their explicit target name.
set(EXTENSIONS du_split_6 du_split_7_2 du_split_8)
set(LIBRARIES ocudu_flexible_o_du_split_6 ocudu_flexible_o_du_split_7_2 ocudu_flexible_o_du_split_8)

foreach (NAME LIB IN ZIP_LISTS EXTENSIONS LIBRARIES)
    # Prepend "o" to the target name to make it consistent with the dynamic one.
    set(TARGET "o${NAME}")
    # "du_split_7_2" -> "SPLIT_7_2", the matching DU_SPLIT_TYPE value.
    string(REPLACE "du_" "" SPLIT_ID "${NAME}")
    string(TOUPPER "${SPLIT_ID}" SPLIT_ID)
    if (DU_SPLIT_TYPE STREQUAL SPLIT_ID)
        set(SPLIT_EXCLUDED 0)
    else ()
        set(SPLIT_EXCLUDED 1)
    endif ()
    add_executable(${TARGET} du.cpp)
    add_backward(${TARGET})
    target_include_directories(${TARGET} PRIVATE ${CMAKE_SOURCE_DIR})
    target_link_libraries(${TARGET} PRIVATE odu_base ${LIB} ocudu_fapi_stats)
    set_target_properties(${TARGET} PROPERTIES
            RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/../${NAME}"  # Path to the binary.
            RUNTIME_OUTPUT_NAME "odu"                                        # Binary name.
            EXCLUDE_FROM_ALL ${SPLIT_EXCLUDED})                                # Built by default only when selected.
    notify_binary_target(${TARGET} FILENAME "${CMAKE_INSTALL_BINDIR}/${TARGET}")
endforeach ()
