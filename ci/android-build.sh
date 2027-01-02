#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 Yuma Kakei <yumasansansan@gmail.com>
# SPDX-License-Identifier: GPL-3.0-or-later
set -euo pipefail

root=$(cd "$(dirname "$0")/.." && pwd)
cd "$root"

android_sdk=${ANDROID_HOME:-${ANDROID_SDK_ROOT:-}}
if [[ -z "$android_sdk" ]]; then
  echo "error: set ANDROID_HOME or ANDROID_SDK_ROOT to an Android SDK" >&2
  exit 1
fi
sdkmanager=$(command -v sdkmanager || true)
if [[ -z "$sdkmanager" ]]; then
  sdkmanager=$(find "$android_sdk/cmdline-tools" -type f -name sdkmanager -print -quit)
fi
if [[ -z "$sdkmanager" ]]; then
  echo "error: sdkmanager was not found in the Android SDK or on PATH" >&2
  exit 1
fi
for tool in cmake ninja clang clang++ java python3; do
  if ! command -v "$tool" >/dev/null 2>&1; then
    echo "error: required build tool '$tool' is not on PATH" >&2
    exit 1
  fi
done

export ANDROID_HOME="$android_sdk"
export ANDROID_SDK_ROOT="$android_sdk"
export PATH="$ANDROID_HOME/platform-tools:$PATH"

git submodule update --init --depth 1 --jobs 4
# Offer Java's AudioTrack beside Oboe: JUCE leaves it out where Oboe works.
# Done by the text, whatever the line endings of the checkout are.
python3 - <<'PATCH'
import pathlib, re
path = pathlib.Path("thirdparty/JUCE/modules/juce_audio_devices/audio_io/juce_AudioIODeviceType.cpp")
text = path.read_bytes()
rule = re.compile(rb"    #if JUCE_USE_ANDROID_OBOE\r?\n     if \(isOboeAvailable\(\)\)\r?\n"
                  rb"         return nullptr;\r?\n    #endif\r?\n")
text, count = rule.subn(b"", text)
if count != 1 and b"return new AndroidAudioIODeviceType();" not in text:
    raise SystemExit("error: JUCE no longer has the AudioTrack device type")
if count == 0 and b"if (isOboeAvailable())\r\n         return nullptr;" in text:
    raise SystemExit("error: could not enable the AudioTrack device type")
path.write_bytes(text)
PATCH
set +o pipefail
yes | "$sdkmanager" --licenses >/dev/null
set -o pipefail
"$sdkmanager" \
  "platform-tools" \
  "platforms;android-35" \
  "build-tools;35.0.0" \
  "ndk;29.0.14206865" \
  "cmake;3.22.1"

# The generated Gradle project signs debug APKs with this keystore and does not
# create it.
keystore="$HOME/.android/debug.keystore"
if [[ ! -f "$keystore" ]]; then
  mkdir -p "$(dirname "$keystore")"
  keytool -genkeypair -keystore "$keystore" -storepass android -keypass android \
    -alias androiddebugkey -keyalg RSA -keysize 2048 -validity 10000 \
    -dname "CN=Android Debug,O=Android,C=US"
fi

for chip in adl opn; do
  preset="${chip}-debug"
  cmake --preset "$preset" \
    -DADLplug_VST3=OFF \
    -DADLplug_LV2=OFF \
    -DADLplug_Standalone=ON \
    -DADLplug_BUILD_TOOLS=OFF \
    -DADLplug_BUILD_TESTS=OFF \
    -DADLplug_PGO=OFF
  cmake --build "build/$preset" --target ADLplug_banks --parallel
done

projucer_build=build/android-projucer
cmake -S thirdparty/JUCE -B "$projucer_build" -G Ninja \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_C_COMPILER=clang \
  -DCMAKE_CXX_COMPILER=clang++ \
  -DJUCE_BUILD_EXTRAS=ON \
  -DJUCE_BUILD_EXAMPLES=OFF
cmake --build "$projucer_build" --target Projucer --parallel
projucer=$(find "$projucer_build" -type f -name Projucer -perm -111 -print -quit)
if [[ -z "$projucer" ]]; then
  echo "error: the Projucer executable was not produced" >&2
  exit 1
fi

for chip in OPL3 OPN2; do
  if [[ "$chip" == OPL3 ]]; then
    preset=adl-debug
    output=ADLplug-Next
  else
    preset=opn-debug
    output=OPNplug-Next
  fi
  generator=(
    python3 ci/android-project.py
    --chip "$chip"
    --projucer "$projucer"
    --version-file "build/$preset/version.txt"
    --banks-dir "$root/build/$preset/banks"
    --output-dir "$root/build/android-project/$output"
  )
  if [[ -z "${DISPLAY:-}" ]] && command -v xvfb-run >/dev/null 2>&1; then
    xvfb-run -a "${generator[@]}"
  else
    "${generator[@]}"
  fi
  (
    cd "build/android-project/$output/Builds/Android"
    bash ./gradlew --no-daemon assembleDebug
  )

  apk=$(find "build/android-project/$output/Builds/Android/app/build/outputs/apk" \
    -type f -name '*.apk' -print -quit)
  if [[ -z "$apk" ]]; then
    echo "error: Gradle did not produce the $output APK" >&2
    exit 1
  fi
  mkdir -p build/android-apk
  cp "$apk" "build/android-apk/$output.apk"
  unzip -t "build/android-apk/$output.apk" >/dev/null
  if ! unzip -l "build/android-apk/$output.apk" | grep -q 'res/.*icon\.png'; then
    echo "error: $output has no launcher icon" >&2
    exit 1
  fi
  # The last -O of a command is the one in effect: the debug build asks for -O0
  # first.
  python3 - "build/android-project/$output/Builds/Android/app/.cxx" <<'CHECK'
import json, pathlib, re, shlex, sys
databases = list(pathlib.Path(sys.argv[1]).rglob("compile_commands.json"))
checked = 0
for database in databases:
    for entry in json.loads(database.read_text()):
        if "CMakeFiles/juce_jni.dir" not in entry["command"] or not entry["file"].endswith((".cc", ".cpp")):
            continue
        levels = [a for a in shlex.split(entry["command"]) if re.fullmatch(r"-O\w+", a)]
        if not levels or levels[-1] != "-O3":
            sys.exit(f"error: {entry['file']} is not built with -O3: {levels}")
        checked += 1
if not checked:
    sys.exit("error: found no compile commands of juce_jni to check")
print(f"{checked} files of juce_jni are built with -O3")
CHECK
  # JUCE looks these up by name when the app starts.
  lib=$(mktemp)
  unzip -p "build/android-apk/$output.apk" lib/arm64-v8a/libjuce_jni.so >"$lib"
  symbols=$("$ANDROID_HOME"/ndk/29.0.14206865/toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-nm -D --defined-only "$lib")
  for symbol in juce_CreateApplication JNI_OnLoad; do
    if ! grep -q "$symbol" <<<"$symbols"; then
      echo "error: $output does not export $symbol and cannot start" >&2
      exit 1
    fi
  done
  rm "$lib"
  echo "Built installable build/android-apk/$output.apk"
done
