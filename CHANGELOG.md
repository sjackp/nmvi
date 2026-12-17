# Changelog

## 0.2.0

NMVI now uses semantic version numbers. For version history, the existing releases `build-1794606036` and `build-1794606036.1` correspond to 0.1.0 and 0.1.1. Their original tags and downloads are unchanged.

Ports VISE 0.7.1's add-on `.ztyp` handling into NMVI's replacement stream provider, including streaming index validation and retaining pending map-type requests during rescans. The provider still targets the VISE 0.6.0 host ABI. Reinstall NMVI after updating VISE. VISE 0.7.1 is recommended. The new provider passed only offline checks on VISE 0.6.0. Marina and NMVI passed in-game tests on VISE 0.7.1 with ViceHook 0.14.0 and 0.14.2. Custom prop (`.ztyp`) loading remains untested in game.

## 0.1.1 (released as `build-1794606036.1`)

Supports ViceHook 0.3.2 or newer on Xbox build 1794606036. The existing game-build, native and resource checks still apply.

On ViceHook 0.14.0 with Xbox build 1794606036, a live run verified startup, the Marina shop and phone app, keyboard navigation, and recalling and storing a boat. Live checks remain open for ViceHook 0.3.2 and 0.13.0, buying and selling, and a second launch.

## Drop-in update

Copy the release ZIP into Vodka and launch normally. NMVI builds the shared menu flows from the game's mounted resources at startup. The ZIP ships without generated Rockstar UI assets.

## 0.1.0 (released as `build-1794606036`)

NMVI lets independent mods share native menu navigation, phone integration and shop screens. Install it once before installing a client such as Brian's Boatworks & Marina. NMVI alone adds no playable menu.
