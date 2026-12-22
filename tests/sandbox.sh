# Source from the project directory. Keep all test applications on a private
# PipeWire instance, including pw-cat, pw-play and pw-dump spawned by Qt.
sandbox=$(mktemp -d)
pid=
cleanup() {
  if [[ -n $pid ]]; then
    kill "$pid" 2>/dev/null || true
    wait "$pid" 2>/dev/null || true
  fi
  rm -rf "$sandbox"
}
trap cleanup EXIT
unset HYPRLAND_INSTANCE_SIGNATURE WAYLAND_DISPLAY DISPLAY DBUS_SESSION_BUS_ADDRESS
unset SPN_SOURCE SPN_TARGET SPN_SINK PIPEWIRE_CORE PIPEWIRE_LATENCY PIPEWIRE_PROPS
export HOME=$sandbox XDG_CONFIG_HOME=$sandbox/config XDG_DATA_HOME=$sandbox/data
export XDG_CACHE_HOME=$sandbox/cache XDG_STATE_HOME=$sandbox/state XDG_RUNTIME_DIR=$sandbox
export PIPEWIRE_RUNTIME_DIR=$sandbox PIPEWIRE_REMOTE=spn-sandbox-$$
export PULSE_SERVER=unix:$sandbox/pulse/native QT_QPA_PLATFORM=offscreen
export LANGUAGE=ru LANG=ru_RU.UTF-8 LC_ALL=ru_RU.UTF-8
assets=$sandbox/.local/share/soundpad-native
mkdir -p "$assets"
ln -s "$PWD/sounds" "$assets/sounds"
if [[ -x build/speech/usr/bin/espeak-ng ]]; then
  ln -s "$PWD/build/speech/usr" "$assets/speech"
fi
PIPEWIRE_CORE=$PIPEWIRE_REMOTE pipewire >"$sandbox/pw.log" 2>&1 &
pid=$!
for _ in {1..100}; do
  if [[ -S $sandbox/$PIPEWIRE_REMOTE ]]; then break; fi
  sleep .05
done
if [[ ! -S $sandbox/$PIPEWIRE_REMOTE ]]; then
  cat "$sandbox/pw.log" >&2
  exit 1
fi

link_ui_test() {
  local name=$1
  local objects=()
  mapfile -d '' -t objects < <(find build/CMakeFiles/soundpad-native.dir -name '*.cpp.o' ! -name main.cpp.o -print0)
  g++ -std=c++20 -fPIC "tests/$name.cpp" "${objects[@]}" \
    $(pkg-config --cflags --libs Qt6Widgets Qt6Multimedia Qt6Svg Qt6Concurrent Qt6Network Qt6Xml libpulse libpipewire-0.3 xkbcommon) \
    -o "build/$name-test"
}
