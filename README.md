# Advanced Character Customization

Expand body sliders and unlock hidden hairstyles and faces for your player or ArFA-sys in Sword Art Online: Fatal Bullet. Everything is available through the game's normal appearance editor. No Cheat Engine or UE4SS GUI tab is needed.

## Features

- The game's body sliders use **−50 to +50** instead of **−10 to +10**. The original points still have their original proportions.
- The native Hair and Face lists keep their stock entries and append hidden v1.1 table options, including NPC variants and Hairless/Faceless. IDs that require an asset but aren't registered in the current game catalog are skipped. Added entries use the table's English names.
- **Character Size (%)** applies −50% to +50% to the character's overall scale using the game's native figure generator. Zero leaves the default scale unchanged.

## Install and use

1. Download the ZIP from [Releases](https://github.com/eluwave/Advanced-Character-Customization/releases). Back up your save files in `%LOCALAPPDATA%/SAOFB/Saved/SaveGames` and exit the game.
2. With the compatible Fatal Bullet UE4SS loader installed, extract the `AdvancedCustomization` folder into `SAOFB/Binaries/Win64/ue4ss/Mods`. The folder should contain `enabled.txt` and `dlls/main.dll`. Replace the old DLL if you're updating.
3. Open appearance editing for your player or ArFA-sys. Use the normal body sliders and scroll the Hair or Face list past the stock options. Confirm or cancel in the usual way.
4. To uninstall, return your look to stock-compatible parts and slider values if desired, save, exit the game, and remove the mod folder.

This build targets Fatal Bullet 1.9.0 on Steam and a compatible UE4SS build at `17e30d5c`. UE4SS is not included. Use offline and restart the game after installing or updating. Extreme slider values or NPC/cross-gender parts may clip with some outfits.

## Build

Build with MSVC x64, Git, the matching UE4SS DLL, and a UE4SS source checkout at `17e30d5c` with its Unreal submodule initialized:

```powershell
.\build.ps1 -Ue4ssSource 'C:\src\RE-UE4SS' -Ue4ssDll 'C:\game\ue4ss\UE4SS.dll'
```

The script runs the slider and catalog regression tests and writes the install ZIP to `dist`. Pass `-GameExe path-to-SAOFB-Win64-Shipping.exe` to also test patching, the native figure getters/setter, and unpatching against a private mapping of the executable. `import_catalog.py path-to-v1.1.CT` regenerates the embedded part catalog. No Cheat Engine installation or CT is needed to play.

## Credits

- **eluwave** for the [original Advanced Character Customization table](https://www.nexusmods.com/saofatalbullet/mods/57) and in-game feedback.
- **T3 Code** for the C++ port and build script.
- **UE4SS Team** for developing and maintaining UE4SS.

## Community

[SAO Modding Discord](https://discord.gg/7DDZ8G7eH8)
