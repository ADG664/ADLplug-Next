#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Yuma Kakei <yumasansansan@gmail.com>
# SPDX-License-Identifier: GPL-3.0-or-later

from __future__ import annotations

import argparse
import os
import re
import subprocess
import xml.etree.ElementTree as ET
from pathlib import Path


ROOT = Path(__file__).resolve().parents[1]
MODULES = (
    "juce_audio_basics",
    "juce_audio_devices",
    "juce_audio_formats",
    # Holds the standalone application: without it the app has nothing to start.
    "juce_audio_plugin_client",
    "juce_audio_processors",
    "juce_audio_processors_headless",
    "juce_audio_utils",
    "juce_core",
    "juce_data_structures",
    "juce_events",
    "juce_graphics",
    "juce_gui_basics",
    "juce_gui_extra",
)


def sources_in_block(text: str, offset: int) -> list[str]:
    match = re.search(r"target_sources\(ADLplug PRIVATE(.*?)\)", text[offset:], re.S)
    if match is None:
        raise ValueError("could not find an ADLplug source list in CMakeLists.txt")
    return re.findall(r'"([^"]+\.(?:c|cc|cpp))"', match.group(1))


def project_sources(chip: str) -> list[str]:
    cmake = (ROOT / "CMakeLists.txt").read_text()
    common_offset = cmake.index("target_sources(ADLplug PRIVATE")
    common = sources_in_block(cmake, common_offset)

    chip_offset = cmake.index('# Chip-specific sources')
    chip_text = cmake[chip_offset:]
    opl_marker = 'if(ADLplug_CHIP STREQUAL "OPL3")'
    opn_marker = 'elseif(ADLplug_CHIP STREQUAL "OPN2")'
    opl_start = chip_text.index(opl_marker)
    opn_start = chip_text.index(opn_marker, opl_start)
    if chip == "OPL3":
        specific = sources_in_block(chip_text, opl_start)
    else:
        specific = sources_in_block(chip_text, opn_start)

    sources = list(dict.fromkeys(common + specific))
    missing = [source for source in sources if not (ROOT / source).is_file()]
    if missing:
        raise ValueError(f"{chip} Android project sources are missing: {', '.join(missing)}")
    return sources


def add_file_group(parent: ET.Element, label: str, files: list[str], project_dir: Path) -> None:
    group = ET.SubElement(parent, "GROUP", {"id": f"grp{len(parent)}", "name": label})
    for index, source in enumerate(files):
        relative = os.path.relpath(ROOT / source, project_dir).replace(os.sep, "/")
        ET.SubElement(
            group,
            "FILE",
            {
                "id": f"src{index}",
                "name": Path(source).name,
                "compile": "1",
                "resource": "0",
                "file": relative,
            },
        )


def create_jucer(chip: str, project_dir: Path, version: str) -> Path:
    is_opl = chip == "OPL3"
    plugin_name = "ADLplug-Next" if is_opl else "OPNplug-Next"
    plugin_code = "ADLM" if is_opl else "OPNM"
    bundle_id = f"jp.yumakakei.{plugin_name.lower().replace('-', '')}"

    project = ET.Element(
        "JUCERPROJECT",
        {
            "id": "ADLNxt" if is_opl else "OPNNxt",
            "name": plugin_name,
            "projectType": "audioplug",
            "version": version,
            "bundleIdentifier": bundle_id,
            "companyName": "Yuma Kakei",
            "companyWebsite": "https://github.com/yumakakei/ADLplug-Next",
            "companyCopyright": "Copyright (c) Yuma Kakei",
            "pluginFormats": "buildStandalone",
            # Projucer names the plugin settings the module reads after these.
            "pluginManufacturerEmail": "yumasansansan@gmail.com",
            "pluginName": plugin_name,
            "pluginDesc": plugin_name,
            "pluginManufacturer": "Yuma Kakei",
            "pluginManufacturerCode": "YmKk",
            "pluginCode": plugin_code,
            "pluginCharacteristicsValue": "pluginIsSynth,pluginWantsMidiIn",
            "defines": "JUCE_STRICT_REFCOUNTEDPOINTER=1\nJUCE_WEB_BROWSER=0\nJUCE_USE_CURL=0\nJUCE_USE_FLAC=0\nJUCE_USE_OGGVORBIS=0\nJUCE_USE_OPUS=0\nJUCE_USE_WEBP=0\nJUCE_USE_MP3AUDIOFORMAT=0\nJUCE_USE_WINDOWS_MEDIA_FORMAT=0",
            "jucerFormatVersion": "1",
        },
    )
    main_group = ET.SubElement(project, "MAINGROUP", {"id": "ADLNextMain", "name": plugin_name})
    add_file_group(main_group, "Plugin", project_sources(chip), project_dir)

    icon = "ADLplug.png" if is_opl else "OPNplug.png"
    ET.SubElement(
        main_group,
        "FILE",
        {
            "id": "appicon",
            "name": icon,
            "compile": "0",
            "resource": "0",
            "file": os.path.relpath(ROOT / "resources/application" / icon, project_dir).replace(os.sep, "/"),
        },
    )

    exporters = ET.SubElement(project, "EXPORTFORMATS")
    android = ET.SubElement(
        exporters,
        "ANDROIDSTUDIO",
        {
            "targetFolder": "Builds/Android",
            "androidMinimumSDK": "24",
            "androidTargetSDK": "35",
            "androidScreenOrientation": "landscape",
            "smallIcon": "appicon",
            "bigIcon": "appicon",
            "microphonePermissionNeeded": "0",
            "androidInternetNeeded": "0",
            "androidReadMediaAudioPermission": "0",
            "androidReadMediaImagesPermission": "0",
            "androidReadMediaVideoPermission": "0",
            "androidExternalWriteNeeded": "0",
        },
    )
    configs = ET.SubElement(android, "CONFIGURATIONS")
    ET.SubElement(
        configs,
        "CONFIGURATION",
        {
            "name": "Debug",
            "isDebug": "1",
            "targetName": plugin_name,
            "androidArchitectures": "arm64-v8a",
        },
    )
    ET.SubElement(
        configs,
        "CONFIGURATION",
        {
            "name": "Release",
            "isDebug": "0",
            "targetName": plugin_name,
            "androidArchitectures": "arm64-v8a",
        },
    )
    module_paths = ET.SubElement(android, "MODULEPATHS")
    module_path = os.path.relpath(ROOT / "thirdparty/JUCE/modules", project_dir).replace(os.sep, "/")
    for module in MODULES:
        ET.SubElement(module_paths, "MODULEPATH", {"id": module, "path": module_path})

    modules = ET.SubElement(project, "MODULES")
    for module in MODULES:
        ET.SubElement(modules, "MODULE", {"id": module, "showAllCode": "1", "useLocalCopy": "0"})

    project_dir.mkdir(parents=True, exist_ok=True)
    project_file = project_dir / f"{plugin_name}.jucer"
    ET.ElementTree(project).write(project_file, encoding="UTF-8", xml_declaration=True)
    return project_file


def append_android_cmake(project_dir: Path, chip: str, bank_dir: Path) -> None:
    cmake_file = project_dir / "Builds/Android/app/CMakeLists.txt"
    contents = cmake_file.read_text()
    marker = "# ADLplug-Next Android dependencies"
    if marker in contents:
        contents = contents[: contents.index(marker)].rstrip() + "\n"

    app_dir = cmake_file.parent
    root_relative = os.path.relpath(ROOT, app_dir).replace(os.sep, "/")
    banks_preset = "adl-debug" if chip == "OPL3" else "opn-debug"
    contents += (
        f"\n{marker}\n"
        f'set(ADLPLUG_ANDROID_ROOT "${{CMAKE_CURRENT_LIST_DIR}}/{root_relative}")\n'
        f'set(ADLPLUG_ANDROID_CHIP "{chip}")\n'
        f'set(ADLPLUG_ANDROID_BANKS_PRESET "{banks_preset}")\n'
        f'set(ADLPLUG_ANDROID_BANKS_DIR "{bank_dir.resolve().as_posix()}")\n'
        'include("${ADLPLUG_ANDROID_ROOT}/ci/android-dependencies.cmake")\n'
    )
    cmake_file.write_text(contents)


def use_newer_ndk(project_dir: Path) -> None:
    # Projucer hardcodes NDK r28, whose Clang 19 has no --embed-dir and whose
    # libc++ has no floating-point std::from_chars.
    gradle_file = project_dir / "Builds/Android/app/build.gradle"
    contents = gradle_file.read_text()
    if "28.1.13356709" not in contents:
        raise ValueError(f"the NDK version to replace is not in {gradle_file}")
    gradle_file.write_text(contents.replace("28.1.13356709", "29.0.14206865"))


def main() -> None:
    parser = argparse.ArgumentParser()
    parser.add_argument("--chip", choices=("OPL3", "OPN2"), required=True)
    parser.add_argument("--projucer", type=Path, required=True)
    parser.add_argument("--version-file", type=Path, required=True)
    parser.add_argument("--banks-dir", type=Path, required=True)
    parser.add_argument("--output-dir", type=Path, required=True)
    args = parser.parse_args()

    version_lines = args.version_file.read_text().splitlines()
    if len(version_lines) < 1:
        raise ValueError(f"no version found in {args.version_file}")
    project_file = create_jucer(args.chip, args.output_dir, version_lines[0])
    subprocess.run([str(args.projucer), "--resave", str(project_file)], check=True)
    append_android_cmake(args.output_dir, args.chip, args.banks_dir)
    use_newer_ndk(args.output_dir)


if __name__ == "__main__":
    main()
