#!/bin/bash
set -eu
cd "$(dirname "$0")"
dest="$HOME/.local"
if [[ -x "$dest/bin/soundpad-native" ]]; then "$dest/bin/soundpad-native" quit; fi
rm -f "$dest/share/applications/soundpad-native-url.desktop" "$dest/share/soundpad-native/GUIDE.md" "$dest/bin/soundpad-native" "$dest/share/applications/soundpad-native.desktop" "$dest/share/icons/hicolor/scalable/apps/soundpad-native.svg" "$HOME/.config/autostart/soundpad-native.desktop"
rm -f "$dest/bin/pulswyn" "$dest/share/icons/hicolor/scalable/apps/"pulswyn{,-symbolic}.svg "$dest/share/metainfo/io.github.pulswyn.Pulswyn.metainfo.xml" "$dest/share/soundpad-native/"{NOTICES.md,theme.qss,soundpad-native.svg,pulswyn-tray.svg}
for f in brand/hicolor/*/apps/pulswyn.png; do rm -f "$dest/share/icons/${f#brand/}"; done
gtk-update-icon-cache -ft "$dest/share/icons/hicolor" || true
for f in icons/*.svg sounds/{Bloom,Impact,Ricochet,Bubbles,Stumble,Lift}.mp3; do if cmp -s "$f" "$dest/share/soundpad-native/$f"; then rm -f "$dest/share/soundpad-native/$f"; fi; done
update-desktop-database "$dest/share/applications"
if [[ -d build/speech/usr && -d "$dest/share/soundpad-native/speech" ]]; then
 while IFS= read -r -d '' item; do
   target="$dest/share/soundpad-native/speech/${item#build/speech/usr/}"
   if [[ -L "$item" && -L "$target" && "$(readlink "$item")" == "$(readlink "$target")" ]];then unlink "$target"
   elif [[ -f "$target" ]] && cmp -s "$item" "$target";then unlink "$target";fi
 done < <(find build/speech/usr/bin build/speech/usr/share build/speech/usr/lib \( -type f -o -type l \) -print0)
fi
