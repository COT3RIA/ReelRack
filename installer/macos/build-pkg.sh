#!/bin/bash
# Builds ReelRec-Setup-macOS.pkg. Run from the repository root after the CMake build:
#   stage/ReelRec.vst3  (the built plugin)   ffmpeg-mac (optional universal FFmpeg binary)
set -euo pipefail
VERSION="0.7.4"
ROOT="pkgroot"
OUT="installer_out"

rm -rf "$ROOT" "$OUT" component.pkg
mkdir -p "$ROOT/Library/Audio/Plug-Ins/VST3" "$ROOT/Library/Application Support/COTERIA/ReelRec" "$OUT"
ditto stage/ReelRec.vst3 "$ROOT/Library/Audio/Plug-Ins/VST3/ReelRec.vst3"

if [ -f ffmpeg-mac ]; then
  install -m 755 ffmpeg-mac "$ROOT/Library/Application Support/COTERIA/ReelRec/ffmpeg"
else
  echo "WARNING: no FFmpeg in this installer, recordings stay as AVI unless FFmpeg is installed separately"
fi

chmod +x installer/macos/scripts/preinstall installer/macos/scripts/postinstall   # the web upload to GitHub drops the executable flag

pkgbuild --root "$ROOT" \
         --identifier com.coteria.reelrec \
         --version "$VERSION" \
         --install-location / \
         --scripts installer/macos/scripts \
         component.pkg

productbuild --distribution installer/macos/distribution.xml \
             --resources installer/macos/resources \
             --package-path . \
             "$OUT/ReelRec-Setup-macOS.pkg"
ls -la "$OUT"
