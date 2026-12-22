#!/bin/bash
set -eu
cd "$(dirname "$0")"/..
root=$PWD
source tests/sandbox.sh
g++ -std=c++20 -O2 -fPIC tests/multi.cpp audio.cpp -o "$sandbox/graph" $(pkg-config --cflags --libs Qt6Concurrent libpipewire-0.3)
cd "$sandbox"
python "$root/tests/fixture.py" reference.wav
for mode in 3 5 6;do
 ./graph "$mode" reference.wav
 python "$root/tests/multi.py" "$mode" reference.wav
done
