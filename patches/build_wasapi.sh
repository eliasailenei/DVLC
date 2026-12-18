#!/bin/sh
# Applies wasapi-exclusive-timer.patch to a copy of VLC 4's wasapi.c and builds out/vlc4/libwasapi_plugin.dll.
# Needs LLVM_MINGW, VLC4_SRC and VLC4_DIR as in ../build.sh.
set -e
HERE="$(cd "$(dirname "$0")" && pwd)"
: "${LLVM_MINGW:?set LLVM_MINGW}" "${VLC4_SRC:?set VLC4_SRC}" "${VLC4_DIR:?set VLC4_DIR}"
OUT="$HERE/../out"; rm -rf "$OUT/wasapi"; mkdir -p "$OUT/wasapi/modules/audio_output" "$OUT/vlc4"
cp "$VLC4_SRC/modules/audio_output/wasapi.c" "$OUT/wasapi/modules/audio_output/wasapi.c"
(cd "$OUT/wasapi" && patch -p1 < "$HERE/wasapi-exclusive-timer.patch")
"$LLVM_MINGW/bin/x86_64-w64-mingw32-clang" -std=gnu17 -O2 -D__PLUGIN__ -DVLC_DYNAMIC_PLUGIN -DMODULE_STRING=\"wasapi\" -DMODULE_NAME=wasapi \
  -DUNICODE -D_UNICODE -D_WIN32_WINNT=0x0A00 -DNDEBUG -DCOBJMACROS -DCONST_VTABLE -DHAVE_ATTRIBUTE_PACKED "-DN_(s)=(s)" "-D_(s)=(s)" \
  -I"$VLC4_SRC/include" -I"$VLC4_SRC/modules/audio_output" -shared -static -o "$OUT/vlc4/libwasapi_plugin.dll" \
  "$OUT/wasapi/modules/audio_output/wasapi.c" "$VLC4_DIR/libvlccore.dll" -lole32 -lksuser -luuid
echo "built: out/vlc4/libwasapi_plugin.dll"
