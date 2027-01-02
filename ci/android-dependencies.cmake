# SPDX-FileCopyrightText: 2026 Yuma Kakei <yumasansansan@gmail.com>
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Native dependencies for the Projucer-generated Android Standalone target.

if(NOT TARGET juce_jni)
  message(FATAL_ERROR "The generated JUCE Android target juce_jni is missing.")
endif()
if(NOT ADLPLUG_ANDROID_CHIP MATCHES "^(OPL3|OPN2)$")
  message(FATAL_ERROR "Unsupported Android chip '${ADLPLUG_ANDROID_CHIP}'.")
endif()
if(NOT EXISTS "${ADLPLUG_ANDROID_BANKS_DIR}/banks.pak")
  message(FATAL_ERROR
    "The instrument bank pack is missing from ${ADLPLUG_ANDROID_BANKS_DIR}; "
    "build the host bank targets first.")
endif()

set_target_properties(juce_jni PROPERTIES
  C_STANDARD 23 C_STANDARD_REQUIRED ON
  CXX_STANDARD 23 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS OFF)

target_include_directories(juce_jni PRIVATE
  "${ADLPLUG_ANDROID_ROOT}/sources"
  "${ADLPLUG_ANDROID_ROOT}/thirdparty/simpleini"
  "${ADLPLUG_ANDROID_ROOT}/thirdparty/libADLMIDI/src"
  "${ADLPLUG_ANDROID_ROOT}/thirdparty/libOPNMIDI/src")
target_compile_definitions(juce_jni PRIVATE
  JUCE_STRICT_REFCOUNTEDPOINTER=1
  JUCE_WEB_BROWSER=0
  JUCE_USE_CURL=0
  JUCE_USE_FLAC=0
  JUCE_USE_OGGVORBIS=0
  JUCE_USE_OPUS=0
  JUCE_USE_WEBP=0
  JUCE_USE_MP3AUDIOFORMAT=0
  JUCE_USE_WINDOWS_MEDIA_FORMAT=0)
set_property(SOURCE "${ADLPLUG_ANDROID_ROOT}/sources/resources.c"
  APPEND PROPERTY COMPILE_OPTIONS "--embed-dir=${ADLPLUG_ANDROID_BANKS_DIR}")

set(ADLplug_UPSTREAM_FLAG_VARIABLES "")
foreach(_kind IN ITEMS C CXX EXE_LINKER SHARED_LINKER MODULE_LINKER)
  foreach(_config IN ITEMS "" _DEBUG _RELEASE _RELWITHDEBINFO _MINSIZEREL)
    set(_variable "CMAKE_${_kind}_FLAGS${_config}")
    set("ADLplug_SAVED_${_variable}" "${${_variable}}")
    list(APPEND ADLplug_UPSTREAM_FLAG_VARIABLES "${_variable}")
  endforeach()
endforeach()
macro(adlplug_restore_upstream_flags)
  foreach(ADLplug_VARIABLE IN LISTS ADLplug_UPSTREAM_FLAG_VARIABLES)
    set("${ADLplug_VARIABLE}" "${ADLplug_SAVED_${ADLplug_VARIABLE}}")
  endforeach()
endmacro()

# The synthesis code cannot keep up with real time without optimisation, and
# the APK is a debug build.
add_compile_options(-O3)
# That reaches the targets made from here on, not juce_jni, which holds JUCE and
# the plugin and is made before this file is included.
target_compile_options(juce_jni PRIVATE -O3)

set(WITH_MIDI_SEQUENCER OFF CACHE BOOL "" FORCE)
set(WITH_XMI_SUPPORT OFF CACHE BOOL "" FORCE)
set(WITH_EMBEDDED_BANKS OFF CACHE BOOL "" FORCE)
set(WITH_HQ_RESAMPLER OFF CACHE BOOL "" FORCE)
set(USE_VGM_FILE_DUMPER OFF CACHE BOOL "" FORCE)
set(USE_NUKED_OPL2_LLE_EMULATOR ON CACHE BOOL "" FORCE)
set(USE_NUKED_OPL3_LLE_EMULATOR ON CACHE BOOL "" FORCE)
set(USE_NUKED_OPN2_LLE_EMULATOR ON CACHE BOOL "" FORCE)
set(USE_NUKED_OPNA_LLE_EMULATOR ON CACHE BOOL "" FORCE)
set(USE_ADLPLUG_OPL3_EMULATOR ON CACHE BOOL "" FORCE)
set(USE_DOSBOX_EMULATOR ON CACHE BOOL "" FORCE)
set(USE_MAME_EMULATOR ON CACHE BOOL "" FORCE)

set(ADLplug_UPSTREAM_MANUFACTURER "Jean Pierre Cimalando")
if(ADLPLUG_ANDROID_CHIP STREQUAL "OPL3")
  set(ADLplug_NAME "ADLplug-Next")
  set(ADLplug_UPSTREAM_NAME "ADLplug")
  set(ADLplug_PLUGIN_CODE "ADLM")
  set(libADLMIDI_STATIC ON CACHE BOOL "" FORCE)
  set(libADLMIDI_SHARED OFF CACHE BOOL "" FORCE)
  set(CMAKE_PROJECT_libADLMIDI_INCLUDE "${ADLPLUG_ANDROID_ROOT}/cmake/UpstreamFlags.cmake")
  add_subdirectory("${ADLPLUG_ANDROID_ROOT}/thirdparty/libADLMIDI"
    "${CMAKE_CURRENT_BINARY_DIR}/libADLMIDI" EXCLUDE_FROM_ALL)
  unset(CMAKE_PROJECT_libADLMIDI_INCLUDE)
  target_compile_definitions(ADLMIDI_static PRIVATE "ADLMIDI_EXPORT=")
  target_compile_definitions(ADLMIDI_static PUBLIC "ADLMIDI_UNSTABLE_API=")
  set(_ADLplug_LLE_SOURCES
    "${ADLPLUG_ANDROID_ROOT}/thirdparty/libADLMIDI/src/chips/ym3812_lle/nopl2.c"
    "${ADLPLUG_ANDROID_ROOT}/thirdparty/libADLMIDI/src/chips/ym3812_lle/nuked_fmopl2.c"
    "${ADLPLUG_ANDROID_ROOT}/thirdparty/libADLMIDI/src/chips/ymf262_lle/nopl3.c"
    "${ADLPLUG_ANDROID_ROOT}/thirdparty/libADLMIDI/src/chips/ymf262_lle/nuked_fmopl3.c")
  set_property(SOURCE ${_ADLplug_LLE_SOURCES} TARGET_DIRECTORY ADLMIDI_static
    APPEND PROPERTY COMPILE_OPTIONS -fwrapv)
  target_compile_definitions(juce_jni PRIVATE ADLPLUG_OPL3)

  add_library(wopl STATIC "${ADLPLUG_ANDROID_ROOT}/thirdparty/libADLMIDI/src/wopl/wopl_file.c")
  set_target_properties(wopl PROPERTIES
    C_STANDARD 23 C_STANDARD_REQUIRED ON POSITION_INDEPENDENT_CODE ON)
  target_include_directories(wopl SYSTEM PUBLIC "${ADLPLUG_ANDROID_ROOT}/thirdparty/libADLMIDI/src")

  add_library(adlplug-opl3-core STATIC
    "${ADLPLUG_ANDROID_ROOT}/sources/opl3/core/core.cc"
    "${ADLPLUG_ANDROID_ROOT}/sources/opl3/core/adlmidi_chip.cc")
  set_target_properties(adlplug-opl3-core PROPERTIES
    CXX_STANDARD 23 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS OFF
    POSITION_INDEPENDENT_CODE ON)
  target_include_directories(adlplug-opl3-core SYSTEM PRIVATE
    "${ADLPLUG_ANDROID_ROOT}/thirdparty/libADLMIDI/src/chips")
  target_link_libraries(ADLMIDI_static PRIVATE $<BUILD_INTERFACE:adlplug-opl3-core>)
  target_link_libraries(juce_jni ADLMIDI_static wopl)
else()
  set(ADLplug_NAME "OPNplug-Next")
  set(ADLplug_UPSTREAM_NAME "OPNplug")
  set(ADLplug_PLUGIN_CODE "OPNM")
  set(libOPNMIDI_STATIC ON CACHE BOOL "" FORCE)
  set(libOPNMIDI_SHARED OFF CACHE BOOL "" FORCE)
  set(CMAKE_PROJECT_libOPNMIDI_INCLUDE "${ADLPLUG_ANDROID_ROOT}/cmake/UpstreamFlags.cmake")
  add_subdirectory("${ADLPLUG_ANDROID_ROOT}/thirdparty/libOPNMIDI"
    "${CMAKE_CURRENT_BINARY_DIR}/libOPNMIDI" EXCLUDE_FROM_ALL)
  unset(CMAKE_PROJECT_libOPNMIDI_INCLUDE)
  target_compile_definitions(OPNMIDI_static PRIVATE "OPNMIDI_EXPORT=")
  target_compile_definitions(OPNMIDI_static PUBLIC "OPNMIDI_UNSTABLE_API=")
  set(_ADLplug_LLE_SOURCES
    "${ADLPLUG_ANDROID_ROOT}/thirdparty/libOPNMIDI/src/chips/nuked_lle/fmopn2.c"
    "${ADLPLUG_ANDROID_ROOT}/thirdparty/libOPNMIDI/src/chips/nuked_lle/fmopna_2608.c"
    "${ADLPLUG_ANDROID_ROOT}/thirdparty/libOPNMIDI/src/chips/nuked_lle/fmopna_2610.c"
    "${ADLPLUG_ANDROID_ROOT}/thirdparty/libOPNMIDI/src/chips/nuked_lle/fmopna_2612.c"
    "${ADLPLUG_ANDROID_ROOT}/thirdparty/libOPNMIDI/src/chips/nuked_lle/nopn2.c"
    "${ADLPLUG_ANDROID_ROOT}/thirdparty/libOPNMIDI/src/chips/nuked_lle/nopn2f.c"
    "${ADLPLUG_ANDROID_ROOT}/thirdparty/libOPNMIDI/src/chips/nuked_lle/nopna.c")
  set_property(SOURCE ${_ADLplug_LLE_SOURCES} TARGET_DIRECTORY OPNMIDI_static
    APPEND PROPERTY COMPILE_OPTIONS -fwrapv)
  target_compile_definitions(juce_jni PRIVATE ADLPLUG_OPN2)

  add_library(wopn STATIC "${ADLPLUG_ANDROID_ROOT}/thirdparty/libOPNMIDI/src/wopn/wopn_file.c")
  set_target_properties(wopn PROPERTIES
    C_STANDARD 23 C_STANDARD_REQUIRED ON POSITION_INDEPENDENT_CODE ON)
  target_include_directories(wopn SYSTEM PUBLIC "${ADLPLUG_ANDROID_ROOT}/thirdparty/libOPNMIDI/src")
  target_link_libraries(juce_jni OPNMIDI_static wopn)
endif()

if(ADLPLUG_ANDROID_CHIP STREQUAL "OPL3")
  set(_ADLplug_MIDI_TARGET ADLMIDI_static)
else()
  set(_ADLplug_MIDI_TARGET OPNMIDI_static)
endif()
set_property(TARGET ${_ADLplug_MIDI_TARGET} PROPERTY POSITION_INDEPENDENT_CODE ON)
get_target_property(_ADLplug_MIDI_OPTIONS ${_ADLplug_MIDI_TARGET} COMPILE_OPTIONS)
if(_ADLplug_MIDI_OPTIONS)
  list(REMOVE_ITEM _ADLplug_MIDI_OPTIONS
    "-fvisibility=hidden" "$<$<COMPILE_LANGUAGE:CXX>:-fvisibility-inlines-hidden>")
  set_property(TARGET ${_ADLplug_MIDI_TARGET} PROPERTY COMPILE_OPTIONS
    "${_ADLplug_MIDI_OPTIONS}")
endif()

set(ADLplug_MEDIAPERCH "${ADLPLUG_ANDROID_ROOT}/thirdparty/MediaPerch")
add_library(mediaperch-resample STATIC
  "${ADLplug_MEDIAPERCH}/modules/dsp/resample/resample.cpp"
  "${ADLplug_MEDIAPERCH}/modules/dsp/resample/design.cpp"
  "${ADLplug_MEDIAPERCH}/modules/shared/transform/transform.cpp")
set_target_properties(mediaperch-resample PROPERTIES
  CXX_STANDARD 23 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS OFF
  POSITION_INDEPENDENT_CODE ON)
target_include_directories(mediaperch-resample PUBLIC
  "${ADLplug_MEDIAPERCH}/modules/dsp/resample"
  "${ADLplug_MEDIAPERCH}/modules/shared/transform")

target_link_libraries(juce_jni mediaperch-resample)

string(HEX "${ADLplug_PLUGIN_CODE}" ADLplug_PLUGIN_CODE_HEX)
string(TOLOWER "${ADLplug_UPSTREAM_NAME}" ADLplug_UPSTREAM_VST2_NAME)
string(SUBSTRING "${ADLplug_UPSTREAM_VST2_NAME}" 0 9 ADLplug_UPSTREAM_VST2_NAME)
string(HEX "${ADLplug_UPSTREAM_VST2_NAME}" ADLplug_UPSTREAM_VST2_NAME_HEX)
string(LENGTH "${ADLplug_UPSTREAM_VST2_NAME_HEX}" ADLplug_UPSTREAM_VST2_NAME_LENGTH)
math(EXPR ADLplug_UPSTREAM_VST2_PADDING "18 - ${ADLplug_UPSTREAM_VST2_NAME_LENGTH}")
string(REPEAT "0" ${ADLplug_UPSTREAM_VST2_PADDING} ADLplug_UPSTREAM_VST2_PADDING)
string(TOUPPER "565354${ADLplug_PLUGIN_CODE_HEX}${ADLplug_UPSTREAM_VST2_NAME_HEX}${ADLplug_UPSTREAM_VST2_PADDING}"
  ADLplug_UPSTREAM_VST2_CLASS)

file(STRINGS "${ADLPLUG_ANDROID_ROOT}/build/${ADLPLUG_ANDROID_BANKS_PRESET}/version.txt"
  ADLplug_ANDROID_VERSION LIMIT_COUNT 2)
list(GET ADLplug_ANDROID_VERSION 1 ADLplug_ANDROID_VERSION_DISPLAY)
target_compile_definitions(juce_jni PRIVATE
  "ADLPLUG_VERSION_DISPLAY=\"${ADLplug_ANDROID_VERSION_DISPLAY}\""
  "ADLPLUG_VENDOR_ID=\"yumakakei\""
  "ADLPLUG_UPSTREAM_NAME=\"${ADLplug_UPSTREAM_NAME}\""
  "ADLPLUG_UPSTREAM_MANUFACTURER=\"${ADLplug_UPSTREAM_MANUFACTURER}\""
  "ADLPLUG_UPSTREAM_VST2_CLASS=\"${ADLplug_UPSTREAM_VST2_CLASS}\"")

