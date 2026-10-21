# SPDX-FileCopyrightText: Copyright (C) 2021-2026 Software Radio Systems Limited
# SPDX-License-Identifier: BSD-3-Clause-Open-MPI


add_library(ocudu_radio STATIC
        plugin_radio_factory.cpp
        radio_factory.cpp
        metrics_decorator/radio_metrics_decorator_factory.cpp
        metrics_decorator/radio_metrics_decorator_impl.cpp)

set(OCUDU_RADIO_DEFINITIONS "")
set(OCUDU_RADIO_LIBRARIES "")

add_subdirectory(realtime_loopback)
list(APPEND OCUDU_RADIO_LIBRARIES ocudu_radio_realtime_loopback)

# The Sionna driver uses the rfsimulator's transport internally (see radio_factory_sionna_impl.cpp), regardless of
# whether "rfsimulator" is itself exposed as a selectable top-level radio driver. Add the subdirectory once, and
# track it so the ENABLE_RFSIM block below does not add it again.
set(RFSIMULATOR_SUBDIR_ADDED OFF)
if (ZEROMQ_FOUND AND ENABLE_ZEROMQ)
    add_subdirectory(rfsimulator)
    set(RFSIMULATOR_SUBDIR_ADDED ON)
    list(APPEND OCUDU_RADIO_LIBRARIES ocudu_radio_rfsimulator)
endif ()

if (ENABLE_RFSIM)
    if (NOT RFSIMULATOR_SUBDIR_ADDED)
        add_subdirectory(rfsimulator)
        list(APPEND OCUDU_RADIO_LIBRARIES ocudu_radio_rfsimulator)
    endif ()
    list(APPEND OCUDU_RADIO_DEFINITIONS -DENABLE_RFSIMULATOR)
endif (ENABLE_RFSIM)

if (UHD_FOUND AND ENABLE_UHD)
    # The UHD library uses RTTI
    set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -frtti")
    add_subdirectory(uhd)
    list(APPEND OCUDU_RADIO_DEFINITIONS -DENABLE_UHD)
    list(APPEND OCUDU_RADIO_LIBRARIES ocudu_radio_uhd)
endif (UHD_FOUND AND ENABLE_UHD)

if (ZEROMQ_FOUND AND ENABLE_ZEROMQ)
    add_subdirectory(zmq)
    list(APPEND OCUDU_RADIO_DEFINITIONS -DENABLE_ZMQ)
    list(APPEND OCUDU_RADIO_LIBRARIES ocudu_radio_zmq)

    add_subdirectory(sionna)
    list(APPEND OCUDU_RADIO_DEFINITIONS -DENABLE_SIONNA)
    list(APPEND OCUDU_RADIO_LIBRARIES ocudu_radio_sionna)
else ()
    message(STATUS "Sionna driver skipped: ZeroMQ absent, the CIR receiver needs it")
endif (ZEROMQ_FOUND AND ENABLE_ZEROMQ)

if (Sidekiq_FOUND AND ENABLE_SIDEKIQ)
    add_subdirectory(sidekiq)
    list(APPEND OCUDU_RADIO_DEFINITIONS -DENABLE_SIDEKIQ)
    list(APPEND OCUDU_RADIO_LIBRARIES ocudu_radio_sidekiq)
endif (Sidekiq_FOUND AND ENABLE_SIDEKIQ)

if (ENABLE_DIFI)
    add_subdirectory(difi)
    list(APPEND OCUDU_RADIO_DEFINITIONS -DENABLE_DIFI)
    list(APPEND OCUDU_RADIO_LIBRARIES ocudu_radio_difi)
endif (ENABLE_DIFI)


add_definitions(${OCUDU_RADIO_DEFINITIONS})
target_link_libraries(ocudu_radio ${OCUDU_RADIO_LIBRARIES} ocudulog dl)

add_to_exported_libs(ocudu_radio)
