#!/bin/bash
set -eu
cd "$(dirname "$0")"/..
source tests/sandbox.sh
unlink "$assets/sounds"
if [[ -L $assets/speech ]];then unlink "$assets/speech";fi
cmake --install build --prefix "$HOME/.local" >/dev/null
app="$HOME/.local/bin/soundpad-native"
export SPN_SOURCE=none SPN_TARGET=none SPN_SINK=none
[[ $(find "$assets/sounds" -type f |wc -l) == 6 ]]
for f in sounds/*.mp3; do cmp "$f" "$assets/$f"; done
for expected in 6 5;do
 "$app" hidden & instance=$!
 for i in {1..100}; do
   if [[ -S "$XDG_RUNTIME_DIR/soundpad-native.rc" ]];then break;fi
   sleep .1
 done
 sleep 1
 count=$("$app" -rc 'GetSoundFileCount()')
 echo "Library size $count"
 [[ $count == $expected ]]
 if [[ $expected == 6 ]];then
 "$app" -rc 'DoSelectIndex(1)'
 "$app" -rc 'DoRemoveSelectedEntries(false)'
 fi
 "$app" quit
 wait "$instance"
done
