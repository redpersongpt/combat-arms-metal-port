#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
: "${LLVM_MINGW:?Set LLVM_MINGW to the extracted official llvm-mingw toolchain directory}"
CXX="$LLVM_MINGW/bin/x86_64-w64-mingw32-clang++"
mkdir -p windows/build
"$CXX" -std=c++20 -O2 -DNDEBUG -D_WIN32_WINNT=0x0601 -IMacPort/cae-lobby/src \
 MacPort/cae-lobby/src/*.cpp MacPort/cae-lobby/src/handlers/*.cpp \
 -static -lws2_32 -o windows/build/cae-lobby.exe
"$CXX" -std=c++20 -O2 windows/src/launcher.cpp -static -municode -mwindows -lws2_32 \
 -o windows/build/CombatArms.exe
