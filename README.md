# Mod Patches

Applies our changes to other mods while the game loads them, so their files stay as their authors made them.

An add-on for GTA San Andreas. It is part of [my custom GTA San Andreas mod set](https://github.com/Jorl17/gtasa-mods), the way in which I play the game. That repository lists all the parts.

## What you need

- GTA San Andreas **1.0 US** (`gta_sa.exe`). Other versions have other addresses, and Steam and Rockstar copies must be downgraded first.
- [Mod Loader](https://github.com/thelink2012/modloader) and an [ASI loader](https://github.com/ThirteenAG/Ultimate-ASI-Loader).
- The original files of the mods in the list below. They belong to their authors and are not in this repository, and neither is `changes.h`, which is made from them.

## Install

1. Install everything under "What you need".
2. Build the add-on, see "Build". There are no ready builds here yet.
3. Close the game and put the `.asi` file into a new folder in `modloader`, for example `modloader/Mod Patches/`.
4. Start the game. The `.log` file next to the add-on says whether it works. To remove the add-on, delete the file again.

It is made for the exact versions of the mods in my own setup, and does nothing for other versions.

I install my own setup with [App Recipes](https://github.com/Jorl17/app-recipes), my personal tool that puts a whole modded game together from a recipe. You do not need it for this add-on.

## Details

This add-on applies our changes to other mods while the game loads them, so that the files of those mods are the originals.
The comment at the top of `mod_patches.c` explains how.

### Change it

1. Put the original and the changed file of each mod in a folder outside this repository, because they belong to their
   authors.
2. Write a list with one line per file, `script|original|changed`, `plugin|original|changed` or `streamed|original|changed`,
   with full Windows paths.
3. Run `python -I make_changes.py <list>` to write `changes.h`.
4. Run `sh build.sh <folder for the tests>`.

A plugin that opens one of the files must be in `HOSTS` in `mod_patches.c`, with the function that it uses to open files. A
plugin with an older C library uses CreateFileA.

### Tests

Run these from the folder of the tests. No test starts the game.

- `test_changes.exe <list>` compares every file, plugin and streamed script with our changed version.
- `test_caller.exe <add-on> <list>` puts a stand-in for Mod Loader between the add-on and Windows.
- `test_game.exe <add-on> <gta_sa.exe> <list> <V_HUD_by_DK22Pac.asi>` runs the code of the game that loads the dance script,
  and the code of [GTA V HUD](https://www.mixmods.com.br/2019/04/gta-v-hud-by-dk22pac-next-gen-old-gen/) that reads `controls.dat`. Start it in a folder with a copy of the HUD, as the comment in
  `test_game.c` says.

## Build

`sh build.sh`, with the `bin` folder of [llvm-mingw](https://github.com/mstorsjo/llvm-mingw) (i686) in `PATH`.

## Licence

GNU General Public License, version 3, see [LICENSE](LICENSE). GTA San Andreas belongs to Rockstar Games, and the other mods to their authors. This project has no connection to them.
