#!/usr/bin/env bash
set -eu
if [[ ${1:-} != isolated ]]; then exec dbus-run-session -- bash "$0" isolated; fi
export GIO_USE_VFS=local
proj=$(cd "$(dirname "$0")"/.. && pwd)
sandbox=$(mktemp -d)
cd "$sandbox"
mkdir -p config/wireplumber/wireplumber.conf.d
echo 'wireplumber.profiles = { spntest = { inherits = [ base ] metadata.sm-settings = required metadata.sm-objects = required policy.standard = required hardware.audio = disabled hardware.bluetooth = disabled hardware.video-capture = disabled } }' > config/wireplumber/wireplumber.conf.d/test.conf
g++ -fPIC -std=c++20 -I"$proj" "$proj"/tests/integrations.cpp "$proj"/integrations.cpp -Wl,--wrap=open,--wrap=write,--wrap=ioctl -o test $(pkg-config --cflags --libs Qt6Widgets libpulse)
export XDG_RUNTIME_DIR=$PWD PIPEWIRE_RUNTIME_DIR=$PWD PIPEWIRE_REMOTE=spn-sandbox-$$ PULSE_SERVER=unix:$PWD/pulse/native PULSE_RUNTIME_PATH=$PWD/pulse XDG_CONFIG_HOME=$PWD/config XDG_STATE_HOME=$PWD/state QT_QPA_PLATFORM=offscreen
unset SPN_TARGET SPN_INSTANCE
PIPEWIRE_CORE=$PIPEWIRE_REMOTE pipewire >pw.log 2>&1 &
pids=$!
trap 'kill $pids 2>/dev/null || true; wait || true; cd "$proj"; python -c "import shutil,sys;shutil.rmtree(sys.argv[1])" "$sandbox"' EXIT
sleep .3
wireplumber -p spntest >wp.log 2>&1 & pids="$pids $!"
pipewire-pulse >pulse.log 2>&1 & pids="$pids $!"
sleep .4
pactl load-module module-null-sink sink_name=test
pacat --volume=60000 --playback --device=test /dev/zero & pids="$pids $!"
sleep .4
function inspect { for i in {1..50}; do result=$(pactl -f json list sink-inputs|jq -c '[.[]|.volume."front-left".value_percent]'); if [[ "$result" = "$1" ]]; then echo "$result";return 0;fi;sleep .06;done;echo "$result";return 1; }
inspect '["92%"]'
QT_LOGGING_RULES="*.info=true" ./test & app=$!
sleep .7
inspect '["23%"]'
pacat --volume=60000 --playback --device=test /dev/zero & pids="$pids $!"
sleep .6
inspect '["23%","23%"]'
wait "$app"
inspect '["92%","92%"]'
