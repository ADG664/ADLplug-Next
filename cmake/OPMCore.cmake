# SPDX-FileCopyrightText: 2027 Yuma Kakei <yumasansansan@gmail.com>
# SPDX-License-Identifier: GPL-3.0-or-later

set(ADLplug_OPM_CORE_SOURCES
  "${PROJECT_SOURCE_DIR}/sources/opm/core/opm_core.cc"
  "${PROJECT_SOURCE_DIR}/sources/opm/core/opm_player.cc"
  "${PROJECT_SOURCE_DIR}/thirdparty/ymfm/src/ymfm_opm.cpp"
  "${PROJECT_SOURCE_DIR}/thirdparty/Nuked-OPM/opm.c")

add_library(adlplug-opm-core STATIC EXCLUDE_FROM_ALL ${ADLplug_OPM_CORE_SOURCES})
adlplug_set_language_standard(adlplug-opm-core)
set_property(TARGET adlplug-opm-core PROPERTY POSITION_INDEPENDENT_CODE ON)
target_include_directories(adlplug-opm-core PUBLIC
  "${PROJECT_SOURCE_DIR}/sources")
target_include_directories(adlplug-opm-core SYSTEM PUBLIC
  "${PROJECT_SOURCE_DIR}/thirdparty/ymfm/src"
  "${PROJECT_SOURCE_DIR}/thirdparty/Nuked-OPM")
adlplug_own_sources(
  "${PROJECT_SOURCE_DIR}/sources/opm/core/opm_core.cc"
  "${PROJECT_SOURCE_DIR}/sources/opm/core/opm_player.cc")
