# Building the plugins

Use Zig 0.17.1, the ViceHook 0.3.2 SDK and a VISE source checkout at `e3be05ee3bf494edc08623b4a35f9392225013b2`. Pass the folder containing VISE's core and sdk directories and the SDK folder containing inc and lib.

```powershell
.\Build.ps1 -Vise ..\VISE -ViceHookSdk ..\ViceHook\SDK
```

Plugins appear in `build`. The player installer ships with a pinned manifest. Use the release ZIP for installation. The repository contains the installer source and transformation recipe, with no game files. The recipe needs no developer folders.
