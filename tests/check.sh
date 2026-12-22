#!/bin/bash
set -eu
cd "$(dirname "$0")"/..
root=$PWD
source tests/sandbox.sh
obj=build/CMakeFiles/soundpad-native.dir/audio.cpp.o
if [[ ! -f $obj || $obj -ot audio.cpp ]]; then obj=audio.cpp; fi
if [[ ! -f build/test_graph.o || build/test_graph.o -ot tests/graph.cpp || build/test_graph.o -ot audio.h ]]; then
 mkdir -p build
 g++ -fPIC -std=c++20 -c tests/graph.cpp -o build/test_graph.o $(pkg-config --cflags Qt6Concurrent libpipewire-0.3)
fi
g++ -fPIC -std=c++20 build/test_graph.o "$obj" -o "$sandbox/graph" $(pkg-config --cflags --libs Qt6Concurrent libpipewire-0.3)
cd "$sandbox"
python "$root/tests/fixture.py" reference.wav
for mode in 1 2 3 4 5 6 7 8;do
 ./graph "$mode" reference.wav
 python "$root/tests/verify.py" "$mode" reference.wav
done
