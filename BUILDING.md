# Building the plugins

Use Zig 0.17.1, the ViceHook 0.3.2 SDK and a VISE source checkout at `e3be05ee3bf494edc08623b4a35f9392225013b2`. Pass the folder containing VISE's core and sdk directories and the SDK folder containing inc and lib.

```powershell
.\Build.ps1 -Vise ..\VISE -ViceHookSdk ..\ViceHook\SDK
```

Plugins appear in `build`. Run `python Package.py` to create the drop-in ZIP under `dist`.

The provider reads stock menu inputs through the mounted game archive and composes the loose UI at launch. The drop-in ZIP includes the built provider, NMVI plugin, VFS configuration and documentation. Keep generated UI files out of release packages. The installer sources are retained for the previous installer-based release.
