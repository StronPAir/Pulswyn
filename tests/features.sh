#!/bin/bash
set -eu
cd "$(dirname "$0")"/..
ulimit -c 0
source tests/sandbox.sh
link_ui_test features
QT_FORCE_STDERR_LOGGING=1 timeout 130 build/features-test
