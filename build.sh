#!/bin/sh
# Builds AppRecipes.ModPatches.asi, and its tests in the folder given as the first argument. The 32-bit clang of llvm-mingw
# must be in PATH. Windows asks for administrator rights to start a program with "patch" in its name, so the tests have
# other names.
set -e
cd "$(dirname "$0")"
CC=i686-w64-mingw32-clang
$CC -O2 -Wall -Wextra -Werror -shared -static -s -o AppRecipes.ModPatches.asi mod_patches.c
[ -n "$1" ] || exit 0
$CC -O1 -Wall -Wextra -static -o "$1/test_changes.exe" test_mod_patches.c
$CC -O1 -Wall -Wextra -static -o "$1/test_caller.exe" test_caller.c
for host in "CLEO.asi" "Urbanize (Junior_Djjr).asi" "ProperShaders.asi"; do
    $CC -O1 -DHOST -shared -static -o "$1/$host" test_caller.c
done
$CC -O1 -DHOST -DHOST_ANSI -shared -static -o "$1/V_HUD_by_DK22Pac.asi" test_caller.c
$CC -O1 -Wall -Wextra -static -Wl,--image-base,0x20000000 -Wl,--disable-dynamicbase -o "$1/test_game.exe" test_game.c
