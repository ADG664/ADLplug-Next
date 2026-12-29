#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 Yuma Kakei <yumasansansan@gmail.com>
# SPDX-License-Identifier: GPL-3.0-or-later
#
# This file is part of ADLplug-Next. The SPDX lines name its copyright holder
# and its license, in the machine-readable form of the REUSE specification: the
# GNU General Public License, version 3 or any later version
# (LICENSES/GPL-3.0-or-later.txt).
#
#   ci/package-arch.sh <artifacts> <directory>
#
# Makes the PKGBUILDs of the packages for Arch Linux, adlplug-next-bin and
# opnplug-next-bin, in the Arch Linux container of CI
# (.github/workflows/ci.yml), as root: installer/arch/PKGBUILD.in, filled in for
# the deb packages of ci/package.sh under <artifacts>, for AVX2 and for AVX-512,
# with the address each gets in the release that this run is for and its
# SHA-256, and beside it the .SRCINFO that the AUR wants. Both files of each
# plugin go into <directory> as archlinux-<chip>.tar, with the version.txt of
# its pack, and ci/publish.sh merges the two into an archive of the release. A
# user runs makepkg on them, and for a release the maintainer commits them to
# the repositories of the two packages in the AUR.
#
# Then it tests them, with the deb packages where makepkg would download them:
#  - makepkg makes a package of each build that ADLplug_ARCH names, which holds
#    what the deb package does, the licenses and the terms of the banks in
#    usr/share/licenses, and refuses any other name;
#  - without ADLplug_ARCH, it makes the package of the build that the processor
#    of this runner can run, by what the dynamic linker says of the processor;
#  - pacman installs that package of both plugins, with the packages they depend
#    on, from the repositories of Arch Linux, and finds every file in its place;
#  - the plugins and programs find all their libraries and symbols there, the
#    libraries that JUCE opens at run time are there as well, and the plugins
#    load;
#  - namcap, which checks packages against the rules of Arch Linux, reports no
#    error.
set -euo pipefail

artifacts=$(cd "$1" && pwd)
mkdir -p "$2"
out=$(cd "$2" && pwd)

# Where the release of this run has its files: a release under the tag that
# was pushed, the Nightly under the tag nightly.
tag=nightly
case ${GITHUB_REF:-} in
  refs/tags/v*) tag=${GITHUB_REF#refs/tags/} ;;
esac

# makepkg refuses to run as root.
builder=makepkg
useradd --create-home "$builder"
as_builder() { runuser --user "$builder" -- "$@"; }
work=$(as_builder mktemp -d)

# What x86-64-v4 is, the dynamic linker knows as well as the PKGBUILD does.
processor=avx2
if grep -q 'x86-64-v4 (supported' <<< "$(/usr/lib/ld-linux-x86-64.so.2 --help)"; then
  processor=avx512
fi

# The one file that a pattern gives.
file_of() {
  local files=("$@")
  if [ ${#files[@]} -ne 1 ] || [ ! -f "${files[0]}" ]; then
    echo "error: one file was expected of: $*" >&2
    exit 1
  fi
  echo "${files[0]}"
}

# Makes a package into a directory, with ADLplug_ARCH if a build is given.
make_package() {  # PKGBUILD's-directory destination [build]
  as_builder mkdir -p "$2"
  (cd "$1" && as_builder env -u ADLplug_ARCH \
    SRCDEST="$work/debs" PKGDEST="$2" BUILDDIR="$work/build" ${3:+"ADLplug_ARCH=$3"} \
    makepkg --force --nodeps --noconfirm)
}

as_builder mkdir "$work/debs"
installed=()
for chip in adl opn; do
  case $chip in
    adl) name=ADLplug-Next summary="FM synthesizer plugins emulating the OPL3 chip" ;;
    opn) name=OPNplug-Next summary="FM synthesizer plugins emulating the OPN2 chip" ;;
  esac
  package=$(tr '[:upper:]' '[:lower:]' <<< "$name")

  as_builder mkdir -p "$work/$chip/$package-bin"
  directory=$work/$chip/$package-bin
  tar -xOf "$(file_of "$artifacts"/*/linux-x86_64-avx2-$chip.tar)" ./version.txt > "$work/$chip/version.txt"
  read -r version < "$work/$chip/version.txt"
  avx2=$(file_of "$artifacts"/*/"${package}_${version}_amd64v3.deb")
  avx512=$(file_of "$artifacts"/*/"${package}_${version}_amd64v4.deb")
  install -m 644 "$avx2" "$avx512" "$work/debs/"

  sed -e "s|@NAME@|$name|g" -e "s|@PACKAGE@|$package|g" -e "s|@SUMMARY@|$summary|g" \
      -e "s|@VERSION@|$version|g" -e "s|@TAG@|$tag|g" \
      -e "s|@SHA256_AVX2@|$(sha256sum < "$avx2" | cut -d ' ' -f 1)|g" \
      -e "s|@SHA256_AVX512@|$(sha256sum < "$avx512" | cut -d ' ' -f 1)|g" \
      installer/arch/PKGBUILD.in > "$directory/PKGBUILD"
  if grep -n '@[A-Z0-9_]*@' "$directory/PKGBUILD"; then
    echo "error: ci/package-arch.sh leaves these places of installer/arch/PKGBUILD.in as they are" >&2
    exit 1
  fi
  (cd "$directory" && as_builder makepkg --printsrcinfo) > "$directory/.SRCINFO"
  echo "== $package-bin/PKGBUILD"
  cat "$directory/PKGBUILD"
  echo "== $package-bin/.SRCINFO"
  cat "$directory/.SRCINFO"
  tar -cf "$out/archlinux-$chip.tar" --owner=0 --group=0 -C "$work/$chip" .

  # The package of each build against its deb package.
  for build in avx2 avx512; do
    echo "== $package-bin, $build"
    make_package "$directory" "$work/packages/$build" "$build"
    mkdir -p "$work/check/$build/$chip/deb" "$work/check/$build/$chip/package"
    bsdtar -xOf "${!build}" data.tar.xz | bsdtar -xf - -C "$work/check/$build/$chip/deb"
    bsdtar -xf "$(file_of "$work/packages/$build/$package-bin"-*.pkg.tar*)" -C "$work/check/$build/$chip/package" usr
    diff -r "$work/check/$build/$chip/deb/usr/share/doc/$package" \
            "$work/check/$build/$chip/package/usr/share/licenses/$package-bin" -x copyright
    rm -r "$work/check/$build/$chip/deb/usr/share/doc" "$work/check/$build/$chip/package/usr/share/licenses"
    diff -r "$work/check/$build/$chip/deb/usr" "$work/check/$build/$chip/package/usr"
  done
  if make_package "$directory" "$work/packages/none" sse2; then
    echo "error: makepkg made a package of a build that there is not" >&2
    exit 1
  fi

  # The package for this processor.
  echo "== $package-bin, for this processor, which the dynamic linker takes for one of $processor"
  make_package "$directory" "$work/packages/here"
  made=$(file_of "$work/packages/here/$package-bin"-*.pkg.tar*)
  bsdtar -xOf "$made" "usr/bin/$name" | cmp - "$work/check/$processor/$chip/deb/usr/bin/$name"
  installed+=("$made")
done

echo "== The installation"
pacman -U --noconfirm "${installed[@]}"
pacman -Qkk adlplug-next-bin opnplug-next-bin
for library in libX11.so.6 libXext.so.6 libXcursor.so.1 libXinerama.so.1 libXrender.so.1 libXrandr.so.2 libXi.so.6; do
  if ! grep -q "^[[:space:]]*$library " <<< "$(ldconfig -p)"; then
    echo "error: $library, which JUCE opens at run time, does not come with the packages" >&2
    exit 1
  fi
done
plugins=()
for name in ADLplug-Next OPNplug-Next; do
  plugins+=("/usr/lib/vst3/$name.vst3/Contents/x86_64-linux/$name.so" "/usr/lib/lv2/$name.lv2/lib$name.so")
done
for binary in /usr/bin/ADLplug-Next /usr/bin/OPNplug-Next "${plugins[@]}"; do
  echo "== $binary"
  ldd -r "$binary" 2>&1 | tee "$work/libraries.txt"
  if grep -E 'not found|undefined symbol|not a dynamic' "$work/libraries.txt"; then
    echo "error: $binary does not find all it needs" >&2
    exit 1
  fi
done
python3 -c 'import ctypes, sys
for plugin in sys.argv[1:]:
    ctypes.CDLL(plugin)
    print("loads:", plugin)' "${plugins[@]}"

echo "== namcap"
namcap -i "$work"/adl/*/PKGBUILD "$work"/opn/*/PKGBUILD "${installed[@]}" | tee "$work/namcap.txt"
if grep ' E: ' "$work/namcap.txt"; then
  echo "error: namcap finds the errors above" >&2
  exit 1
fi
ls -l "$out"
