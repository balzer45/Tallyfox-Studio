#!/usr/bin/env bash
# Installs Tallyfox Studio for the current user (no root needed), in both places OBS looks:
#   ~/.local/share/obs-studio/plugins/<name>/<name>.so   OBS 33 and newer
#   ~/.config/obs-studio/plugins/<name>/bin/64bit/<name>.so   OBS 31 and 32 (OBS 33 skips it
#   when the first one is there)
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
name=tallyfox-studio
src="$here/$name"
new_root="${XDG_DATA_HOME:-$HOME/.local/share}/obs-studio/plugins"
old_root="${XDG_CONFIG_HOME:-$HOME/.config}/obs-studio/plugins"

if [[ -d "$HOME/.var/app/com.obsproject.Studio" ]] && ! command -v obs > /dev/null; then
  echo "Note: you seem to run the Flatpak OBS. This build is for the distribution's"
  echo "obs-studio package (pacman -S obs-studio) and will not load in the Flatpak."
fi

for root in "$new_root" "$old_root"; do
  if [[ -d "$root/openmix-studio" ]]; then
    echo "Removing OpenMix Studio (this plugin's old name) from $root/openmix-studio"
    rm -r "$root/openmix-studio"
  fi
done

# copy to a temporary name, then rename over: safe even while OBS is running
put() { # put <from> <to>
  mkdir -p "$(dirname "$2")"
  cp "$1" "$2.new"
  mv -f "$2.new" "$2"
}
put_data() { # put_data <plugin folder>
  rm -rf "$1/data"
  mkdir -p "$1/data"
  cp -r "$src/data/." "$1/data/"
}

put "$src/$name.so" "$new_root/$name/$name.so"
put_data "$new_root/$name"
put "$src/bin/64bit/$name.so" "$old_root/$name/bin/64bit/$name.so"
put_data "$old_root/$name"

echo "Installed to $new_root/$name (OBS 33 and newer)"
echo "         and $old_root/$name (OBS 31 and 32)."
echo "Restart OBS to load it."
