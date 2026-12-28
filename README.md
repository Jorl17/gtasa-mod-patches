# Mod Patches

Small changes to mods by other people, made while the game loads them. The files of those mods stay as their authors made them. **You cannot install it from this repository alone.** The changes themselves are made from files of other authors, so they are not here. If you are a modder, you can use the code for your own changes.

This is one part of [my custom GTA San Andreas mod set](https://github.com/Jorl17/gtasa-mods), the way in which I play the game.

## What you need

- GTA San Andreas **1.0 US** (`gta_sa.exe`). If you have the Steam or the Rockstar version, downgrade it to 1.0 US first.
- [Mod Loader](https://github.com/thelink2012/modloader) and an [ASI loader](https://github.com/ThirteenAG/Ultimate-ASI-Loader).
- [CLEO](https://github.com/cleolibrary/CLEO4), because the add-on starts with it.
- For each mod that you want to change: the original file and your changed version of it.
- [Python 3](https://www.python.org) and [llvm-mingw](https://github.com/mstorsjo/llvm-mingw), to build the add-on.

## Install

1. Install everything under "What you need", and download this repository.
2. Make the file `changes.h` with your own changes, see [Your own changes](#your-own-changes).
3. Build the add-on, see [Build and tests](#build-and-tests). You get the file `AppRecipes.ModPatches.asi`.
4. Close the game. Make a new folder in `modloader`, for example `modloader/Mod Patches`, and copy the file into it.
5. Start the game. Then open `AppRecipes.ModPatches.log`, which is in the same folder. It has the line `1.4.0 on.` and one line for each file that was changed or not changed.

To remove the add-on, delete that folder. All mods are then as before.

I normally install my whole game with [App Recipes](https://github.com/Jorl17/app-recipes), my personal installer. You do not need it here.

## Your own changes

1. Put the original and the changed file of each mod into a folder outside this repository, because they belong to their authors.
2. Write a list as a text file, with one line for each file and full Windows paths:

       script|<original>|<changed>
       plugin|<original>|<changed>
       streamed|<original>|<changed>

   `script` is for every file that a mod opens itself, such as a script, a shader or a list. `plugin` is for an `.asi`, whose size must not change. `streamed` is for a script of the game from `script.img`, whose size must not change either.
3. Run `python -I make_changes.py <list>`. It writes `changes.h`. With `--add`, the changes that are already in `changes.h` stay.

A plugin that opens one of the `script` files must be in the table `HOSTS` in `mod_patches.c`, with the function that it uses to open files. The table contains [CLEO](https://github.com/cleolibrary/CLEO4), [GTA V HUD](https://www.mixmods.com.br/2019/04/gta-v-hud-by-dk22pac-next-gen-old-gen/), [Urbanize](https://www.mixmods.com.br/2026/02/urbanize/) and [Proper Shaders](https://www.patreon.com/djjr). Most plugins use `CreateFileW`, and those with an older C library use `CreateFileA`.

## How it works

- **Files that a mod opens.** We replace the function that opens files in the import table of the plugins in `HOSTS`. For a file from the list, we return a temporary file with the changes. Windows deletes it when it is closed.
- **Plugins.** We change the bytes in memory. For a plugin that is loaded after ours, we do this when Windows has loaded the file and before any code of that file runs.
- **Scripts of the game.** Some scripts are loaded from `script.img` only when they are necessary, for example the one for dancing. We change the copy in memory each time.

We change a file only when its checksum is that of the original, a plugin only when its build time and all old bytes match, and a script of the game only when all old bytes match. A newer version of a mod stays as it is.

[Mod Loader](https://github.com/thelink2012/modloader) finds out which mod opens a file from the return address of the call, and looks in the folder of that mod. So we call the original function with a return address inside that plugin.

### Addresses in gta_sa.exe 1.0 US

We read, call or change these addresses:

| Address | Name in the source | What it is |
|---|---|---|
| `0x40CAB3` | `watch_streamed_scripts` | the call with which the game loads a script from script.img |


## Build and tests

Put the `bin` folder of [llvm-mingw](https://github.com/mstorsjo/llvm-mingw) in `PATH` and run this in a shell such as [Git Bash](https://git-scm.com/downloads), with a new folder for the tests. Without the folder, only the add-on is built. `changes.h` must exist:

    sh build.sh <folder for the tests>

Run the tests from that folder. They need your list with the original and changed files. None of them starts the game.

- `test_changes.exe <list>` compares every file, plugin and script after our changes with your changed version.
- `test_caller.exe <add-on> <list>` opens the files with a stand-in for [Mod Loader](https://github.com/thelink2012/modloader) between the add-on and Windows.
- `test_game.exe <add-on> <gta_sa.exe> <list> <V_HUD_by_DK22Pac.asi>` runs the code of the game that loads the dance script, and the code of [GTA V HUD](https://www.mixmods.com.br/2019/04/gta-v-hud-by-dk22pac-next-gen-old-gen/) that reads `controls.dat`. It works only when your list changes these two. Start it in a folder with a copy of the HUD, as the comment at the top of `test_game.c` explains.

## Licence

GNU General Public License, version 3, see [LICENSE](LICENSE). GTA San Andreas belongs to Rockstar Games, and the other mods belong to their authors. This project has no connection to them.
