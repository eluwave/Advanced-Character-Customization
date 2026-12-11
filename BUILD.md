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
- Saves live in `%LOCALAPPDATA%/SAOFB/Saved/SaveGames`. Restart after installing or updating. To uninstall, you can first save a stock-compatible look, then exit and remove the mod folder.

## Credits

- **eluwave** — [original customization table](https://www.nexusmods.com/saofatalbullet/mods/57) and in-game feedback.
- **T3 Code** — C++ port and build script.
- **UE4SS Team** — UE4SS.
