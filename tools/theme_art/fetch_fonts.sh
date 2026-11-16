#!/bin/sh
# Download the open fonts the theme art and mockups use (not kept in git).
#   DejaVu (Bitstream Vera licence), Fira Sans (OFL), unscii (public domain).
set -e
D=${1:-fonts}
mkdir -p "$D" && cd "$D"
curl -sSL -o dv.zip https://github.com/dejavu-fonts/dejavu-fonts/releases/download/version_2_37/dejavu-fonts-ttf-2.37.zip
unzip -qo -j dv.zip '*DejaVuSans.ttf' '*DejaVuSans-Bold.ttf' '*DejaVuSansCondensed.ttf' '*DejaVuSansCondensed-Bold.ttf' \
    '*DejaVuSerifCondensed-Bold.ttf'
rm dv.zip
curl -sSL -o FiraSans-Bold.ttf https://github.com/mozilla/Fira/raw/master/ttf/FiraSans-Bold.ttf
curl -sSL -o unscii-16.ttf http://viznut.fi/unscii/unscii-16.ttf
ls
