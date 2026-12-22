#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")"
./build.sh
dest="$HOME/.local"
if [[ -x "$dest/bin/soundpad-native" ]]; then "$dest/bin/soundpad-native" quit; fi
stage=$(mktemp -d)
trap 'rm -rf "$stage"' EXIT
DESTDIR="$stage" cmake --install build
mkdir -p "$dest/bin" "$dest/share/soundpad-native/sounds"
cp -a --update=none "$stage$dest/share/soundpad-native/sounds/." "$dest/share/soundpad-native/sounds/"
rm -rf "$stage$dest/share/soundpad-native/sounds"
cp -a "$stage$dest/share/." "$dest/share/"
install -m755 "$stage$dest/bin/soundpad-native" "$dest/bin/.pulswyn-new-$$"
mv -f "$dest/bin/.pulswyn-new-$$" "$dest/bin/soundpad-native"
ln -sfn soundpad-native "$dest/bin/pulswyn"
gtk-update-icon-cache -ft "$dest/share/icons/hicolor" || true
mkdir -p "$dest/share/applications"
cat > "$dest/share/applications/soundpad-native.desktop" <<DESKTOP
[Desktop Entry]
Name=Pulswyn
GenericName=Soundboard
GenericName[ru]=Саундпад
Comment=Play sounds through speakers and microphone
Comment[ru]=Саундпад для микрофона и динамиков
Keywords=Soundpad;Саундпэд;Звуки;Микрофон;
Exec="$dest/bin/soundpad-native"
Icon=pulswyn
StartupWMClass=soundpad-native
Terminal=false
Type=Application
Categories=AudioVideo;Audio;Mixer;
DESKTOP
cat > "$dest/share/applications/soundpad-native-url.desktop" <<DESKTOP
[Desktop Entry]
Name=Pulswyn Import
Exec="$dest/bin/soundpad-native" --web %u
Type=Application
NoDisplay=true
Terminal=false
Icon=pulswyn
MimeType=x-scheme-handler/soundpad;
DESKTOP
desktop-file-validate "$dest/share/applications/soundpad-native"{,-url}.desktop
update-desktop-database "$dest/share/applications"
