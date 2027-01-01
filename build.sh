#!/usr/bin/env bash
set -eu
cd "$(dirname "$0")"
sdk=${SDK:-../sdk}
tool="$sdk/llvm/bin/x86_64-w64-mingw32"
mkdir -p build
flags=(-O3 -ffp-contract=off -std=c++20 -static -DUNICODE -D_UNICODE -D_WIN32_WINNT=0x0A00 -DNOMINMAX -Isrc -idirafter "$sdk/quickjs" -I"$sdk/ucrt64/include" -Wall -Wextra -Wno-missing-field-initializers)
for unit in quickjs libregexp libunicode dtoa cutils; do
 "$tool-clang" -O2 -DNDEBUG -D_GNU_SOURCE -D__USE_MINGW_ANSI_STDIO '-DCONFIG_VERSION="2025-09-13"' -c "$sdk/quickjs/$unit.c" -o "build/js-$unit.o"
done
"$tool-windres" relay.rc build/relay.o
for unit in network renderer main terminal;do
 "$tool-clang++" "${flags[@]}" -c "src/$unit.cpp" -o "build/$unit.o"
done
"$tool-clang++" "${flags[@]}" -municode -mwindows -s -Wl,--no-insert-timestamp -o build/TAF-Relay-Native.exe build/{main,network,terminal,renderer,relay}.o -L"$sdk/ucrt64/lib" -lxmp -lopus -lssh2 -lssl -lcrypto -lcrypt32 -lbcrypt -lz -lws2_32 -ld3d11 -ldxgi -ld3dcompiler -lgdi32 -luser32 -ldwmapi -lshell32 -lcomdlg32 -lole32 -luuid -lwinmm -lcomctl32 build/js-{quickjs,libregexp,libunicode,dtoa,cutils}.o -lwinpthread
