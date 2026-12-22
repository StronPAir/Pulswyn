#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")"
mkdir -p build/speech
cd build/speech
pacman -Sp --print-format '%l %h' extra/espeak-ng extra/libsonic extra/pcaudiolib | while read -r url hash; do
 file=${url##*/}
 for mirror in "https://geo.mirror.pkgbuild.com/extra/os/x86_64/$file" "$url";do
  curl -fsSL --max-time 25 -o "$file" "$mirror" && echo "$hash  $file" |sha256sum -c - && break
 done
 echo "$hash  $file" |sha256sum -c -
 bsdtar -xf "$file" usr
done
ESPEAK_DATA_PATH=$PWD/usr/share/espeak-ng-data LD_LIBRARY_PATH=$PWD/usr/lib usr/bin/espeak-ng -v ru -w test.wav 'Проверка голоса'
