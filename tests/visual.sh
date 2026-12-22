#!/bin/bash
set -eu
cd "$(dirname "$0")"/..
source tests/sandbox.sh
link_ui_test visual
rsvg-convert brand/dusk.svg > build/dusk.png
ffmpeg -v error -y -f lavfi -i testsrc2=size=480x270:rate=15 -t 3 -c:v mpeg4 build/demo.mp4
timeout 120 build/visual-test
for scale in 1.25 1.5 2; do
 SIZE_ONLY=1 QT_SCALE_FACTOR=$scale timeout 60 build/visual-test
done
