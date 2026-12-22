#!/bin/bash
set -eu
cd "$(dirname "$0")"/..
ulimit -c 0
g++ -std=c++20 -fPIC tests/studio.cpp build/CMakeFiles/soundpad-native.dir/studio.cpp.o -o build/studio-test $(pkg-config --cflags --libs Qt6Widgets Qt6Concurrent)
source tests/sandbox.sh
ffmpeg -loglevel error -stream_loop -1 -i sounds/Bloom.mp3 -t 12 -ac 2 -ar 48000 "$sandbox/input.wav"
export SPN_CAPTURE_FILE=$sandbox/input.wav
# Session-manager-free streams need explicit channel ports in this sandbox.
mkdir -p "$XDG_CONFIG_HOME/pipewire/client.conf.d"
cat > "$XDG_CONFIG_HOME/pipewire/client.conf.d/20-validation.conf" <<'EOF'
stream.rules = [
 { matches = [ { media.class = "Stream/Output/Audio" } ]
 actions = { update-props = { node.param.PortConfig = { direction = Output mode = dsp format = { mediaType = audio mediaSubtype = raw format = F32 rate = 48000 channels = 2 position = [ FL FR ] } } } } }
 { matches = [ { media.class = "Stream/Input/Audio" } ]
 actions = { update-props = { node.param.PortConfig = { direction = Input mode = dsp format = { mediaType = audio mediaSubtype = raw format = F32 rate = 48000 channels = 2 position = [ FL FR ] } } } } }
]
EOF
for format in wav mp3 m4a; do
rm -f "$XDG_CONFIG_HOME/Local/SoundpadValidation.conf"
SPN_FORMAT="$format" QT_FORCE_STDERR_LOGGING=1 timeout 180 build/studio-test
done
