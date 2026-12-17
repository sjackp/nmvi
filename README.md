# NMVI — Native Menus VI

*Mods that feel like they belong.*

NMVI lets independent mods share native menu navigation, phone integration and shop screens. Install it once before installing a client such as Brian's Boatworks & Marina. NMVI alone adds no playable menu.

## Requirements

Windows x64, Windows PowerShell 5.1, GTA VI Xbox 1.0.2.1 (1794606036) running through Vodka, VISE 0.6.0 and ViceHook 0.3.2. The installer checks the tested dependencies and specific entries in your original `data.rpf`. Other builds are unsupported.

## Install

1. Close the game. Install the [VISE 0.6.0 Windows x64 runner bundle](https://github.com/letilav0/VISE/releases/tag/v0.6.0) and ViceHook 0.3.2 first. Keep VISE’s loader, profiles and plugins directory in the Vodka folder. ViceHook.dll belongs in `mods`.
2. Extract `NMVI-Native-Menus-VI-1794606036.zip` to a separate folder. Run `Install.cmd` as your normal Windows user.
3. If prompted, select the Vodka folder containing `vodka.exe` and the game folder containing `data.rpf`. Wait for the success message, then launch normally.

The installer reads your archive and builds loose UI files locally. Keep the ZIP for removal. No Python or archive replacement is required.

## Check, update or remove

From PowerShell in the extracted folder, run `.\Install.cmd -Check` for a read-only check. To choose folders explicitly, append `-Runner "D:\Vodka" -GameDir "D:\GTA VI"` with your own folders. To update, rerun the new installer. To remove, close the game and run `.\Install.cmd -Uninstall` from the matching package.

The installer keeps original files under `NMVI-installed` in the runner. It restores backups when removing unchanged files and leaves later edits alone. Keep that folder private.

## Compatibility

The installer backs up and replaces the standard VISE VFS provider. Existing VFS settings must enable VFS and stream overrides, use `NativeUIVI-probe/stream` and disable RPF overrides. Resolve conflicts with other providers before installing. Remove dependent clients before uninstalling NMVI. Shared flow caches generated at launch are left in place.

## Credits

VISE by letilav0 and ViceHook by Ethan Aldrich. Native declarations are based on the ScriptHook VI NativeDB. See `licenses` for notices. This is an independent mod with no affiliation with Rockstar Games.
