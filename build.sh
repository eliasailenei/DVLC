#!/bin/sh
# Builds DVLC with llvm-mingw: the VLC 3 plugin, the VLC 4 plugin and the standalone test dvproto.exe.
#
#   LLVM_MINGW   llvm-mingw root (the folder that contains bin/x86_64-w64-mingw32-clang++.exe)
#   VLC3_SRC     VLC 3.0.x source tree (any 3.0.x tag)        VLC3_DIR  VLC 3.0.x install folder (64-bit)
#   VLC4_SRC     VLC 4 source at the commit of your nightly   VLC4_DIR  that nightly's folder
#
# Set the VLC3 pair, the VLC4 pair, or both. Output goes to out/vlc3 and out/vlc4.
# "sh build.sh install" also copies each plugin into its VLC folder and refreshes the plugin cache
# (needs write access to that folder).
set -e
HERE="$(cd "$(dirname "$0")" && pwd)"
: "${LLVM_MINGW:?set LLVM_MINGW}"
CC="$LLVM_MINGW/bin/x86_64-w64-mingw32-clang"; CXX="$LLVM_MINGW/bin/x86_64-w64-mingw32-clang++"
OUT="$HERE/out"; mkdir -p "$OUT/obj3" "$OUT/obj4" "$OUT/vlc3" "$OUT/vlc4"
BASE="-D__PLUGIN__ -DMODULE_STRING=\"dolbyvision\" -DMODULE_NAME=dolbyvision -D_FILE_OFFSET_BITS=64 -DUNICODE -D_UNICODE -D_WIN32_WINNT=0x0A00 -DNDEBUG"
CXXD="-Drestrict=__restrict"
LIBS="-lmfplat -lmfuuid -ld3d11 -ld3dcompiler -ldxgi -lole32 -loleaut32 -luuid -luser32"

install_plugin() { # dll, vlc dir
  cp "$1" "$2/plugins/codec/"
  (cd "$2" && ./vlc-cache-gen.exe plugins >/dev/null 2>&1 || true)
  echo "installed into $2/plugins/codec"
}

if [ -n "$VLC3_SRC" ] && [ -n "$VLC3_DIR" ]; then
  INC="-I$VLC3_SRC/include -I$HERE/src"
  "$CXX" -std=c++17 -O2 -Wall -Wno-unused-const-variable $CXXD $BASE $INC -c "$HERE/src/dvcore.cpp" -o "$OUT/obj3/dvcore.o"
  "$CXX" -std=c++17 -O2 -Wall $CXXD $BASE $INC -c "$HERE/src/dolbyvision_vlc3.cpp" -o "$OUT/obj3/dolbyvision.o"
  "$CXX" -shared -static -o "$OUT/vlc3/libdolbyvision_plugin.dll" "$OUT/obj3/dolbyvision.o" "$OUT/obj3/dvcore.o" "$VLC3_DIR/libvlccore.dll" $LIBS
  echo "built: out/vlc3/libdolbyvision_plugin.dll"
  [ "$1" = "install" ] && install_plugin "$OUT/vlc3/libdolbyvision_plugin.dll" "$VLC3_DIR"
fi

if [ -n "$VLC4_SRC" ] && [ -n "$VLC4_DIR" ]; then
  DEFS="$BASE -DVLC_DYNAMIC_PLUGIN"
  INC="-I$VLC4_SRC/include -I$VLC4_SRC/modules/video_chroma -I$HERE/src"
  "$CC"  -std=gnu17 -O2 $DEFS $INC -c "$VLC4_SRC/modules/video_chroma/dxgi_fmt.c" -o "$OUT/obj4/dxgi_fmt.o"
  "$CXX" -std=c++17 -O2 -Wno-ignored-attributes $CXXD $DEFS $INC -c "$VLC4_SRC/modules/video_chroma/d3d11_fmt.cpp" -o "$OUT/obj4/d3d11_fmt.o"
  "$CXX" -std=c++17 -O2 -Wall -Wno-unused-const-variable $CXXD $DEFS $INC -c "$HERE/src/dvcore.cpp" -o "$OUT/obj4/dvcore.o"
  "$CXX" -std=c++17 -O2 -Wall $CXXD $DEFS $INC -c "$HERE/src/dolbyvision_vlc4.cpp" -o "$OUT/obj4/dolbyvision.o"
  "$CXX" -shared -static -o "$OUT/vlc4/libdolbyvision_plugin.dll" "$OUT/obj4/dolbyvision.o" "$OUT/obj4/dvcore.o" "$OUT/obj4/d3d11_fmt.o" "$OUT/obj4/dxgi_fmt.o" "$VLC4_DIR/libvlccore.dll" $LIBS
  echo "built: out/vlc4/libdolbyvision_plugin.dll"
  [ "$1" = "install" ] && install_plugin "$OUT/vlc4/libdolbyvision_plugin.dll" "$VLC4_DIR"
fi

"$CXX" -std=c++17 -O2 -DUNICODE -D_UNICODE -D_WIN32_WINNT=0x0A00 "$HERE/src/dvcore.cpp" "$HERE/src/dvproto.cpp" -o "$OUT/dvproto.exe" -static $LIBS
echo "built: out/dvproto.exe"
