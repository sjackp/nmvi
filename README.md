# NMVI 0.2.0 — Native Menus VI

[**Download**](https://github.com/sjackp/nmvi/releases/latest) · [Install](#player-installation) · [Getting help](#getting-help) · [Discord](https://discord.gg/H2VmPuv2kh) · [Fluxer](https://fluxer.gg/Z0qk4uIE)

## Requirements

- Windows x64, standard Vodka and GTA VI Xbox 1.0.2.1 (build `1794606036`).
- [ViceHook 0.3.2 or newer](https://github.com/0x000NULL/vicehook/releases). The author tested 0.13.0 and 0.14.0 in game with keyboard and mouse. The Marina integration was also tested in game on 0.14.2.
- [VISE 0.7.1, Windows x64 runner bundle](https://github.com/letilav0/VISE/releases/tag/v0.7.1) is recommended. The new provider passed only offline checks on VISE 0.6.0. Marina 1.0.4 and NMVI 0.2.0 were tested in game on VISE 0.7.1 with ViceHook 0.14.0 and 0.14.2.

## About NMVI

NMVI is a GTA VI mod framework for adding client screens to the game's native shop and phone flows. Its VISE stream provider reads and verifies menu resources from the installed game at launch, builds screens from client recipes, and adds routes to the shared flows. Its runtime discovers the client's ASI exports, coordinates shop ownership, and registers phone tiles through VISE. A framework-only install leaves players with the stock menus.

Your client supplies the screen layout and event bindings, its declarations and exports, and the gameplay code behind them. For example, Brian's Boatworks & Marina uses NMVI to open its native shop screens and register the Personal Vessel phone tile. Marina handles the dock prompt, previews, transactions, and fleet state. [Brian's Boatworks & Marina source](https://github.com/sjackp/brians-boatworks-marina)

## Mod author quickstart

1. Install the supported framework and dependencies using the player steps below. All paths here are relative to the folder containing `vodka.exe`.
2. Include [`sdk/nmvi.h`](sdk/nmvi.h), build your Windows x64 ASI, and install it as `mods/<name>.asi`. Export `NMVI_GetClient` for a shop and `NMVI_GetPhone` for a phone app. Return descriptors with static lifetime, their struct size, and `NMVI_ABI_VERSION` (currently 1). NMVI looks up the exports by name.
3. For a shop, put `client.ini` in `NativeUIVI-probe/stream/clients/<id>/`. Match the lowercase folder name, INI ID, and ASI client ID. Put `recipe.txt` in that same folder to generate your screens. For a phone app, include a recipe output for its phone screen and install the app's PNG in `scripts/`.
4. Restart the game so the provider can compose the routes before the game caches the native flows. Check `vise.log` for composition and `ViceHook.log` for runtime binding.

### Minimal contextual shop declaration

This excerpt reduces Marina's declaration to its entry screen. A corresponding recipe must generate `clients/marina/marina_services.zmt` under the stream folder. The published Marina recipe has five shop screens and a phone screen. Use your own IDs and resources for a new mod.

```ini
[client]
id = marina
title = Brian's Marina
route = to_brians_marina
channels = MARINA
screens = marina_services
```

The route opens the first screen in `screens`. For a group, list the screen basenames separated by `|`, with each name starting with the client ID followed by `_`. Use a distinct route and uppercase channel prefix.

```cpp
#include "nmvi.h"

static const NMVI_Shop* shop = nullptr;

// A contextual shop handles its private events on its own script tick.
static const NMVI_Client client{
    sizeof(NMVI_Client), NMVI_ABI_VERSION, "marina",
    nullptr, nullptr, nullptr
};

NMVI_CLIENT_EXPORT const NMVI_Client* NMVI_GetClient() {
    return &client;
}

NMVI_CLIENT_EXPORT void NMVI_BindShop(const NMVI_Shop* api) {
    if (api && api->size >= sizeof(NMVI_Shop) && api->abi == NMVI_ABI_VERSION)
        shop = api;
}
```

On the client's ViceHook script thread, call `shop->open(&client)` when the player activates your prompt and the API is bound. The SDK defines return values 0 and 1 as accepted. Use `active` to query the session, `link` with a declared sibling screen name to navigate, and `link` with a null target to return to the entry. Call `end` when the session finishes, including after an external close. The example shows registration and binding. Your own script tick supplies the prompt and session logic.

For a hotkey shop, use `resource`, `hotkey`, and `rows` in place of `screens`. The resource basename starts with `nui_vi_` and the route with `to_nui_vi_`. List one to eight row labels separated by `|`. NMVI uses Ctrl+Shift plus the declared function key (F1–F12 except F6, F8, F11, and F12) and delivers one-based row callbacks while the client owns the shop session. Bind the screen events to `<channels>_FOCUS_<row>`, `<channels>_PICK_<row>`, and `<channels>_BACK` and keep routes, channels, and shortcuts distinct across clients.

### Phone registration

Export `NMVI_GetPhone` and return an `NMVI_Phone` descriptor with the app ID, title, event channel prefix, row count (1–64), and selection callback. For app ID `personal_vessel`, the matching screen is `NativeUIVI-probe/stream/phone/personal_vessel/nmvi_app_personal_vessel.zmt` and the icon is `scripts/nmvi_app_personal_vessel.png`. The app ID can differ from the shop ID, as it does in Marina.

NMVI registers the tile when its composed phone route and icon are available. On launch it calls the optional `publish` callback to refresh your datastore, then tries the route `to_nmvi_app_<id>`. The phone screen uses `to_settings_main` for Back. For row selection, bind events to the exact prefix plus the one-based row number. For example, Marina uses prefix `MARINA_SLOT_` and first event `MARINA_SLOT_1`.

### Client recipes

A `recipe.txt` starts with `nmvi-recipe 1`. Its `source` records identify stock UI entries by size, SHA-256, and archive row. Its `tree` records identify an output path and expected SHA-256, followed by the instructions that assemble the screen. Output paths are relative to `NativeUIVI-probe/stream` and can target the client's own shop folder or a correctly named phone screen. The provider verifies the recipe's screens before writing them and rebuilds declared outputs on launch. Distribute the recipe, your ASI, declarations and original assets. Keep generated game-derived screens private. See the [recipe reader](src/ClientRecipe.hpp) and [Marina's recipe](https://github.com/sjackp/brians-boatworks-marina/blob/main/drop-in/recipe.txt).

## Player installation

Close Vodka and the game. If migrating from a legacy installer, use its matching uninstall first, with Marina before NMVI.

1. Install the [VISE Windows x64 runner bundle](https://github.com/letilav0/VISE/releases).
2. Copy [ViceHook's runtime DLL](https://github.com/0x000NULL/vicehook/releases) into `mods`. Keep VISE's root `xinput1_4.dll`. ViceHook 0.14.2 does not ship a standalone loader in its main ZIP. Its optional loader command can replace the VISE loader when given a separate loader and `-Replace`. In a VISE runner, copy only `bin/ViceHook.dll` to `mods` and skip ViceHook's `install.bat`.
3. Back up `plugins/vise-vfs.asi` and `vise-vfs.ini`, then extract `NMVI-Native-Menus-VI-0.2.0.zip` into the folder containing `vodka.exe`. If you're installing Marina, its ZIP already includes NMVI.
4. Install your client mod, then launch Vodka.

Reinstall NMVI after updating VISE. A VISE update can restore its stock `plugins/vise-vfs.asi`. Both providers hook the same streaming functions, so keep one copy active. NMVI's replacement supports VISE 0.7.1's add-on `.ztyp` handling, including deferring MapTypesStore requests until companion assets are registered. Custom prop (`.ztyp`) loading remains untested in game.

If Marina 1.0.2 downgraded ViceHook, close Vodka, back up the DLL in `mods`, and reinstall your preferred [official ViceHook runtime](https://github.com/0x000NULL/vicehook/releases) there. Keep VISE's root loader and copy only `bin/ViceHook.dll` into `mods`. Skip ViceHook's `install.bat` in a VISE runner. If you intend to use the old Marina undo, run it before restoring ViceHook.

To remove NMVI, remove its client mods first, delete `mods/NMVI.asi` and restore VISE's provider and configuration from your backup.

## Troubleshooting

- **Stock menu only.** In the runner's `vise.log`, look for `[nmvi]` lines about the stream path, recipe and stock hashes, missing screens, or rejected declarations. Confirm that `vise-vfs.ini` points to `NativeUIVI-probe/stream` and that the NMVI provider is installed. A failed composition can leave the corresponding stock flow in use.
- **Composed shop fails to open.** Check `ViceHook.log` for NMVI's compatibility and client discovery messages. Check the ASI export names, descriptor sizes and ABI, matching client IDs, and `NMVI_BindShop` for a contextual client.
- **Phone tile or route missing.** Check `vise.log` for the phone screen and flow, then `ViceHook.log` for picture, tile, and route messages. Confirm the PNG filename, phone screen basename, and exported app ID match. Restart after changing client files.

## Getting help

For questions, bug reports or ideas, join the community on [Discord](https://discord.gg/H2VmPuv2kh) or [Fluxer](https://fluxer.gg/Z0qk4uIE) and start a post in **#feedback**. Use one post per bug or idea.

## Credits

VISE by letilav0 and ViceHook by Ethan Aldrich. Native declarations are based on the ScriptHook VI NativeDB. See `licenses/NMVI` in the release. NMVI is an independent mod with no affiliation with Rockstar Games.
