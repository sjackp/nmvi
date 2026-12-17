param([Parameter(Mandatory)][string]$Vise,[Parameter(Mandatory)][string]$ViceHookSdk,[string]$Zig='zig')
$ErrorActionPreference='Stop'
$dest = Join-Path $PSScriptRoot 'build'
[IO.Directory]::CreateDirectory($dest) | Out-Null
$env:ZIG_LOCAL_CACHE_DIR = Join-Path $dest 'cache'
$inc = @("-I$Vise/core/include","-I$Vise/sdk/include","-I$ViceHookSdk/inc")
function Build-Plugin($name, $options) {
    & $Zig c++ -target x86_64-windows-gnu -shared -O2 @options -o "$dest/$name"
    if ($LASTEXITCODE) { throw "Build failed for $name" }
    Get-FileHash -LiteralPath "$dest/$name"
}
$common = @('-std=c++17','-Wall','-Wextra','-Werror') + $inc
$vfs = "$Vise/plugins/vise-vfs/src"
Build-Plugin 'vise-vfs.asi' @('-s','-std=c++20','-DUNICODE','-D_UNICODE','-DWIN32_LEAN_AND_MEAN','-DNOMINMAX',
    "-I$Vise/core/include","-I$Vise/core/src","-I$Vise/sdk/include","-I$vfs","-I$PSScriptRoot/src",
    "$PSScriptRoot/provider/plugin_entry.cpp","$vfs/fidevice_hook.cpp","$PSScriptRoot/provider/shop_stream.cpp",
    "$PSScriptRoot/src/NmviProvider.cpp","$Vise/core/src/hook_memory.cpp","$Vise/core/src/thread_suspend.cpp")
Build-Plugin 'NMVI.asi' ($common + @('-s',"-I$PSScriptRoot/sdk","-I$PSScriptRoot/src","$PSScriptRoot/src/NMVI.cpp","$ViceHookSdk/lib/ViceHook.lib",'-luser32'))
