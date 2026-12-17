# Building the plugins

Use Zig 0.17.1, the ViceHook 0.3.2 SDK and the official VISE `v0.6.0` and `v0.7.1` source trees. Pass 0.6.0 through `-Vise` for core and SDK headers and 0.7.1 through `-ViseVfs` for the VFS stream index and file-device hook. Pass the ViceHook SDK folder containing `inc` and `lib`.

```powershell
.\Build.ps1 -Vise ..\VISE-0.6.0 -ViseVfs ..\VISE-0.7.1 -ViceHookSdk ..\ViceHook\SDK
```

Plugins appear in `build`. Run `python Package.py` to create the drop-in ZIP under `dist`.

The provider reads stock menu inputs through the mounted game archive and composes the loose UI at launch. The drop-in ZIP includes the built provider, NMVI plugin, VFS configuration and documentation. Keep generated UI files out of release packages. The installer sources are retained for the previous installer-based release.

The provider builds against the VISE 0.6.0 SDK and host ABI 1.7 with the newer 0.7.1 VFS sources for add-on `.ztyp` support. The 0.7.1 host (ABI 1.8) accepts that older ABI. VISE and ViceHook are separate player requirements. Install the replacement provider as `plugins/vise-vfs.asi` so only one streaming hook is active.
