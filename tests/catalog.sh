#!/usr/bin/env bash
# Reuse the production catalog object and replace only network providers.
set -euo pipefail
cd "$(dirname "$0")/.."
build="${1:-build}"
tmp="$(mktemp -d)"
trap 'rm -rf -- "$tmp"' EXIT
"$(qmake6 -query QT_INSTALL_LIBEXECS)/moc" online/catalog.h -o "$tmp/moc_catalog.cpp"
c++ -fPIC -std=c++20 -I. tests/catalog.cpp "$tmp/moc_catalog.cpp" \
    "$build/CMakeFiles/soundpad-native.dir/online/catalog.cpp.o" \
    $(pkg-config --cflags --libs Qt6Widgets Qt6Test Qt6Network Qt6Svg) \
    -o "$tmp/test"
QT_QPA_PLATFORM=offscreen QT_FORCE_STDERR_LOGGING=1 "$tmp/test"
