# Build & mod notes

## Build

Use MSVC x64, Git, and Fatal Bullet UE4SS source at `17e30d5c`. Initialize the `deps/first/Unreal` submodule and use the matching Shipping x64 `UE4SS.dll`.

```powershell
.\build.ps1 -Ue4ssSource 'C:\src\RE-UE4SS' -Ue4ssDll 'C:\game\ue4ss\UE4SS.dll'
```

The script runs the slider and catalog tests and writes the install ZIP to `dist/`. Pass `-GameExe path-to-SAOFB-Win64-Shipping.exe` to also test patching, native figure getters and setters, and unpatching against a private mapping of the executable. Run `import_catalog.py path-to-v1.1.CT` to regenerate the embedded part catalog. You don't need Cheat Engine or the table to play.

## In-game notes

- Stock slider positions keep their original proportions. Character Size is the first body slider; zero leaves the default scale unchanged.
- Scroll past the stock Hair and Face options for hidden entries, including supported NPC variants. Hairless and Faceless are last in their lists. Parts that need an unregistered asset are skipped.
- Extreme slider values or NPC and cross-gender parts can clip with some outfits.
- Saves live in `%LOCALAPPDATA%/SAOFB/Saved/SaveGames`. Restart after installing or updating.
- Use offline. If you previously installed Easy Gender and Name Change, disable its standalone copy before launching.
- The [integrated gender and name features](https://github.com/eluwave/Easy-Gender-and-Name-Change) let you keep or change your name after editing. Choose your existing gender to edit your current appearance.

## Extra body sliders (experimental)

Character Size stays first, followed by all other body sliders in English alphabetical order. Calf Thickness, Chest Height, Chest Separation, Foot Size and Forearm Thickness are available for both genders. Zero is neutral. Some outfits may clip.

Confirming body changes in an active campaign writes the five values separately from the native save, e.g. `%LOCALAPPDATA%\SAOFB\Saved\AdvancedCustomization\Slot01-Player.ini` and `Slot01-ArFA-sys.ini`. The gameplay character and gender preview use this profile. Saving a Creation Data preset writes its own five values alongside the profile, e.g. `Slot01-Player-F-Creation03.ini`. Built-in templates and presets without a matching file use zero for all five sliders. Re-save older presets to store their extra values. No file is written without a valid slot. Back up these files separately. Before reusing a slot for a new campaign, move its files out of this folder with the game closed. Names use separate .txt files and do not change your character name.

## Preset navigation

- The first tab lists **Current** and your saved presets. Selecting **Current** restores the look from editor entry. Simply switching tabs keeps your edits.
- Press **L** and choose a slot. After the game saves the look, enter a preset name in the in-game name widget. Confirm a blank name for **Creation Data #**. Canceling the name prompt keeps the prior label; it does not undo the slot save.
- Hold **Shift** while selecting a saved row to rename without applying it. Names are stored in UTF-8 .txt files alongside the extra slider profiles, separate from character names.
- **Backspace** in the editor returns to gender selection without a confirmation dialog. **Backspace** on gender selection exits without confirming changes.

## Before uninstalling

If you have saved to Creation Data slots 6–20, **do not remove the mod before migrating your save**. Move any presets you want to keep into slots 1–5, back up your save, set `VanillaSave=1` in the mod's `CreationData.ini`, relaunch, and save normally with the mod still installed. This discards the extra presets from the saved copy. Exit and remove the mod folder. Without migration, an unmodded game cannot safely load a save containing extra slots.

If you only used slots 1-5, save a stock-compatible look, exit the game and remove the mod folder.

## Credits

- **eluwave** — [original customization table](https://www.nexusmods.com/saofatalbullet/mods/57) and in-game feedback.
- **Sol 6.2** — C++ port and build script.
- **UE4SS Team** — UE4SS.
