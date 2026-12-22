#!/bin/bash
# Real HTTPS queries and temporary downloads. Run visual.sh once first.
set -eu
cd "$(dirname "$0")"/..
if [[ ${1:-} != isolated ]]; then exec setsid --wait dbus-run-session -- bash tests/live.sh isolated; fi
bus=$DBUS_SESSION_BUS_ADDRESS
source tests/sandbox.sh
export GIO_USE_VFS=local DBUS_SESSION_BUS_ADDRESS=$bus PULSE_RUNTIME_PATH=$sandbox/pulse
mkdir -p "$XDG_CONFIG_HOME/wireplumber/wireplumber.conf.d"
echo 'wireplumber.profiles = { spntest = { inherits = [ base ] metadata.sm-settings = required metadata.sm-objects = required policy.standard = required hardware.audio = disabled hardware.bluetooth = disabled hardware.video-capture = disabled } }' > "$XDG_CONFIG_HOME/wireplumber/wireplumber.conf.d/test.conf"
wireplumber -p spntest >"$sandbox/wp.log" 2>&1 & wp=$!
pipewire-pulse >"$sandbox/pulse.log" 2>&1 & pulse=$!
trap 'kill "$wp" "$pulse" 2>/dev/null || true; cleanup' EXIT
sleep 1
pactl load-module module-null-sink sink_name=preview
export PULSWYN_LIVE_TEST=1 QT_FORCE_STDERR_LOGGING=1
pactl load-module module-null-sink sink_name=voicecheck
pactl set-default-sink preview
parec --device=preview.monitor --rate=8000 --channels=1 --format=s16le >"$sandbox/speaker.raw" & sp=$!
parec --device=voicecheck.monitor --rate=8000 --channels=1 --format=s16le >"$sandbox/mic.raw" & mp=$!
trap 'kill "$sp" "$mp" "$wp" "$pulse" 2>/dev/null || true; cleanup' EXIT
if [[ ${STREAM_ONLY:-} == 1 ]]; then
  PULSWYN_STREAM_TEST=1 timeout 60 build/transfers-test
else
  timeout 240 build/visual-test
fi
kill "$mp" "$sp" || true
python - "$sandbox" <<'PY'
import numpy as np,sys
for filename in ("speaker","mic"):
    data=np.fromfile(sys.argv[1]+"/"+filename+".raw",dtype="<i2")
    peak=np.max(np.abs(data.astype(float)))
    print(filename,len(data),peak)
    assert len(data)>8000 and (peak>10 if filename=="speaker" else peak==0)
PY
