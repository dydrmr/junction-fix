#!/bin/sh
# Tests on this machine, then the .asi with zig (pip install ziglang). On Windows with Visual Studio, use CMake.
set -e
cd "$(dirname "$0")"
mkdir -p build
CORE="src/core/junction.cpp src/core/fix.cpp src/core/menu.cpp src/core/probe.cpp src/vicehook/game.cpp src/overlay.cpp src/mod.cpp"
g++ -std=c++17 -Wall -Wextra -Werror -g -fsanitize=address,undefined -isystem tests/host -isystem SDK/inc -Isrc \
    tests/mod_test.cpp $CORE -o build/mod_test
build/mod_test
${ZIG:-python3 -m ziglang} c++ -target x86_64-windows-gnu -std=c++17 -O2 -s -shared -Wall -Wextra -Werror \
    -DNOMINMAX -DWIN32_LEAN_AND_MEAN -DUNICODE -D_UNICODE -isystem SDK/inc -Isrc \
    src/plugin.cpp $CORE SDK/lib/ViceHook.lib -luser32 -o build/junction-fix.dll
[ "$(head -c 2 build/junction-fix.dll)" = MZ ] || { echo "not a Windows DLL"; exit 1; }
mv build/junction-fix.dll build/junction-fix.asi
