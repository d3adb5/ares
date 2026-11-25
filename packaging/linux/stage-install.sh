#!/usr/bin/env bash
# Stage an Ares install tree for a distribution package.
#
# The distribution package jobs add dependency metadata and installation
# hooks after these payload checks.
#
# Usage: stage-install.sh --mcpp <staging-dir> --result target/.last-result.json
set -euo pipefail

if [[ ${1:-} != --mcpp ]]; then
  printf 'usage: stage-install.sh --mcpp <staging-dir> --result target/.last-result.json\n' >&2
  exit 2
fi
shift
root=${1:?pass the mcpp staging directory}
python3 "$(dirname "${BASH_SOURCE[0]}")/stage-mcpp-install.py" "$@"

# What the user sees if it is missing: no entry in the application menu, a
# generic icon in the tray, or a package that installs and then cannot be
# started at all.
required=(
  usr/bin/ares
  usr/lib/systemd/user/ares.service
  usr/share/applications/io.github.d3adb5.Ares.desktop
  usr/share/applications/io.github.d3adb5.Ares.terminal.desktop
  usr/share/icons/hicolor/scalable/apps/ares.svg
  usr/share/metainfo/io.github.d3adb5.Ares.metainfo.xml
  usr/share/ares/apps.json
  usr/share/ares/web/index.html
)
missing=()
for path in "${required[@]}"; do
  [ -e "$root/$path" ] || missing+=("$path")
done
if [ ${#missing[@]} -ne 0 ]; then
  printf 'stage-install: the staged tree is missing %s\n' "${missing[*]}" >&2
  printf 'stage-install: check that systemd and udev paths resolve through pkg-config\n' >&2
  exit 1
fi

# Built only when their dependencies were found, so their absence is reported
# rather than fatal - it still changes what the package offers.
for path in \
  usr/bin/ares-gamemode \
  usr/share/applications/io.github.d3adb5.Ares.GameMode.desktop \
  usr/share/icons/hicolor/scalable/status/ares-tray.svg
do
  [ -e "$root/$path" ] || printf 'stage-install: note: %s was not built\n' "$path" >&2
done

find "$root" \( -type f -o -type l \) -printf '%P\n' | sort
