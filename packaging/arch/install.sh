#!/usr/bin/env bash
# Installs OpenMix Studio for the current user (no root needed).
# OBS loads plugins from ~/.config/obs-studio/plugins/<name>/bin/64bit.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
dest="${XDG_CONFIG_HOME:-$HOME/.config}/obs-studio/plugins"

if [[ -d "$HOME/.var/app/com.obsproject.Studio" ]] && ! command -v obs > /dev/null; then
  echo "Note: you seem to run the Flatpak OBS. This build is for the distribution's"
  echo "obs-studio package (pacman -S obs-studio) and will not load in the Flatpak."
fi

mkdir -p "$dest"
if [[ -d "$dest/openmix-studio" ]]; then
  echo "Replacing the existing copy in $dest/openmix-studio"
  rm -r "$dest/openmix-studio"
fi
cp -r "$here/openmix-studio" "$dest/"
echo "Installed to $dest/openmix-studio. Restart OBS to load it."
