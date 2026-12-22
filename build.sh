#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")"
if ! command -v espeak-ng >/dev/null && [[ ! -x build/speech/usr/bin/espeak-ng ]]; then
  ./speech.sh || echo "Optional eSpeak NG unavailable" >&2
fi
cmake -S . -B build -G Ninja -DPULSWYN_LOCAL_SPEECH=ON -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$HOME/.local"
cmake --build build --parallel "${JOBS:-1}"
