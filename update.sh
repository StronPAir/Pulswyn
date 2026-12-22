#!/bin/bash
set -eu
cd "$(dirname "$0")"
./install.sh
exec "$HOME/.local/bin/soundpad-native"
