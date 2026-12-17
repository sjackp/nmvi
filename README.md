# NMVI — Native Menus VI (drop-in)

*Mods that feel like they belong.*

NMVI lets independent mods share native menu navigation, phone integration and shop screens. On its own it adds no playable menu.

## Requirements

Windows x64, GTA VI Xbox 1.0.2.1 (build 1794606036) running through Vodka. Other builds are unsupported.

## Install

Close the game first, then copy into the Vodka folder (the one with `vodka.exe`) in this order:

1. [VISE 0.6.0](https://github.com/letilav0/VISE/releases/tag/v0.6.0), Windows x64 runner bundle
2. ViceHook 0.3.2, with `ViceHook.dll` in `mods`
3. The contents of this ZIP. Replace files when asked.
4. Any mod that uses NMVI, such as Brian's Boatworks & Marina

Launch normally. There is no installer.

This ZIP replaces `plugins/vise-vfs.asi` and `vise-vfs.ini`. Keep a copy of your own if you changed them. If you update or reinstall VISE, copy this ZIP again afterwards.

**Coming from the installer version?** Close the game and run its `Install.cmd -Uninstall` first: Marina, then NMVI.

## What happens at launch

No Rockstar files are included. While the game loads, NMVI asks the game for its own menu files, checks them, and writes the combined menus under `NativeUIVI-probe/stream`. They are deleted and rebuilt on every launch. Keep them private.

If anything does not match, NMVI leaves the stock menus in use and writes the reason to `vise.log` on lines starting with `[nmvi]`.

## Remove

Remove mods that use NMVI first. Then delete `mods/NMVI.asi` and the `NativeUIVI-probe` folder, and copy VISE's own `plugins/vise-vfs.asi` and settings back.

## Credits

VISE by letilav0 and ViceHook by Ethan Aldrich. Native declarations are based on the ScriptHook VI NativeDB. See `licenses/NMVI`. This is an independent mod with no affiliation with Rockstar Games.
