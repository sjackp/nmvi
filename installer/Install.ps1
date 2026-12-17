# Windows PowerShell 5.1. Only the runner receives files.
[CmdletBinding(DefaultParameterSetName='Install')]
param([string]$GameDir,[string]$Runner,
    [Parameter(ParameterSetName='Verify')][switch]$Check,
    [Parameter(ParameterSetName='Remove')][switch]$Uninstall)
$ErrorActionPreference = 'Stop'
$here = $PSScriptRoot
function Pick($text) {
    Add-Type -AssemblyName System.Windows.Forms
    $d = New-Object Windows.Forms.FolderBrowserDialog
    $d.Description = $text
    if ($d.ShowDialog() -ne 'OK') { throw 'Cancelled.' }
    $d.SelectedPath
}
function Sha([byte[]]$bytes) {
    $s = [Security.Cryptography.SHA256]::Create()
    try { [BitConverter]::ToString($s.ComputeHash($bytes)).Replace('-', '') } finally { $s.Dispose() }
}
function Check-Hash($file,$expected) {
    if (![IO.File]::Exists($file) -or (Sha ([IO.File]::ReadAllBytes($file))) -ne $expected) {
        throw "Missing or incompatible file: $file"
    }
}
function Target([string]$rel) {
    if ($rel -notmatch '^[a-z0-9_-]+(/[a-z0-9_-]+)*(\.[a-z0-9_-]+)+$' -or $rel -match '\.rpf($|\.)') {
        throw "Invalid destination: $rel"
    }
    $path = $Runner
    foreach ($part in $rel.Split('/')) {
        $path = [IO.Path]::Combine($path,$part)
        if ((Test-Path -LiteralPath $path) -and ([IO.File]::GetAttributes($path) -band [IO.FileAttributes]::ReparsePoint)) {
            throw "Linked destination: $path"
        }
    }
    if ([IO.Directory]::Exists($path)) { throw "Expected file: $path" }
    $path
}
# Replace a directory entry, never truncate the existing file through a hard link.
function Write-Safe($path,[byte[]]$bytes) {
    $dir = [IO.Path]::GetDirectoryName($path)
    [IO.Directory]::CreateDirectory($dir) | Out-Null
    $tmp = [IO.Path]::Combine($dir,[IO.Path]::GetRandomFileName())
    $stream = [IO.File]::Open($tmp,'CreateNew','Write','None')
    try {
        try { $stream.Write($bytes,0,$bytes.Length) } finally { $stream.Dispose() }
        if ([IO.File]::Exists($path)) { $previous = "$tmp.old"
            [IO.File]::Replace($tmp,$path,$previous)
            [IO.File]::Delete($previous) }
        else { [IO.File]::Move($tmp,$path) }
    } finally { if ([IO.File]::Exists($tmp)) { [IO.File]::Delete($tmp) } }
}
try {
    Check-Hash "$here\mod.json" '491d54e8b79d79cc00988e482a21b08b39b66eeb5649e84b11f2bec544030cea'
    $mod = Get-Content -LiteralPath "$here\mod.json" -Raw -Encoding UTF8 | ConvertFrom-Json
    Write-Host $mod.name
    $config = "$env:APPDATA\app.skuza.vodka\launcher-config.json"
    if ((!$Runner -or (!$GameDir -and !$Uninstall)) -and (Test-Path -LiteralPath $config)) {
        $paths = (Get-Content -LiteralPath $config -Raw -Encoding UTF8 | ConvertFrom-Json).paths
        if (!$GameDir -and $paths.gameDir) { $GameDir = $paths.gameDir }
        if (!$Runner -and $paths.larpExe) { $Runner = Split-Path -Parent $paths.larpExe }
    }
    if (!$Runner) { $Runner = Pick 'Select the Vodka folder (contains vodka.exe)' }
    $Runner = (Resolve-Path -LiteralPath $Runner).ProviderPath
    if (![IO.File]::Exists("$Runner\vodka.exe")) { throw "vodka.exe is not in $Runner" }
    if (!$Check -and (Get-Process vodka -ErrorAction SilentlyContinue)) { throw 'Close the game first.' }
    $record = "NMVI-installed/$($mod.id)"
    $state = Target "$record/files.json"
    $valid = @($mod.files.psobject.Properties.Name) + @($mod.resources.psobject.Properties.Name)
    $old = @{}
    if ([IO.File]::Exists($state)) {
        $saved = Get-Content -LiteralPath $state -Raw -Encoding UTF8 | ConvertFrom-Json
        foreach ($item in $saved) {
            if ($valid -cnotcontains $item.path -or $old.ContainsKey($item.path) -or $item.hash -notmatch '^[a-f0-9]{64}$') {
                throw 'Invalid install record.'
            }
            if ($item.original) {
                Check-Hash (Target "$record/backup/$($item.path).bak") $item.original
            }
            $old[$item.path] = $item
        }
    }
    foreach ($rel in $valid) {
        $null = Target $rel
        $null = Target "$record/backup/$rel.bak"
    }
    if ($Uninstall) {
        if (!$old.Count) { throw 'No installation record found.' }
        if ($mod.id -eq 'nmvi' -and [IO.File]::Exists((Target 'NMVI-installed/marina/files.json'))) {
            throw 'Uninstall Marina first.'
        }
        foreach ($rel in $old.Keys) {
            $path = Target $rel
            $item = $old[$rel]
            if ([IO.File]::Exists($path) -and (Sha ([IO.File]::ReadAllBytes($path))) -ne $item.hash) {
                Write-Warning "Kept changed file: $rel"
            } elseif ($item.original) {
                Write-Safe $path ([IO.File]::ReadAllBytes((Target "$record/backup/$rel.bak")))
            } elseif ([IO.File]::Exists($path)) { [IO.File]::Delete($path) }
        }
        [IO.Directory]::Move("$Runner/$record","$Runner/$record-removed-$([guid]::NewGuid())")
        Write-Host "Removed $($mod.name)."
        exit 0
    }
    foreach ($need in $mod.requires) {
        Write-Host "Checking $($need.name)"
        Check-Hash (Target $need.path) $need.sha256
    }
    $ini = Target 'vise-vfs.ini'
    if ([IO.File]::Exists($ini)) {
        $text = Get-Content -LiteralPath $ini -Raw
        foreach ($rule in @('enabled\s*=\s*true','stream_dir\s*=\s*NativeUIVI-probe[/\\]stream','enable_stream_overrides\s*=\s*true','allow_rpf_overrides\s*=\s*false')) {
            if ($text -notmatch "(?m)^\s*$rule\s*$") { throw "Incompatible vise-vfs.ini. See README." }
        }
    } elseif ($mod.id -eq 'marina') { throw 'Install NMVI first.' }
    if (!$GameDir) { $GameDir = Pick 'Select the GTA VI folder (contains data.rpf)' }
    Check-Hash "$here\recipe.txt" '2be030b42ea30069c845a3808b3ab7af733227f13f755d4b043cf51e4d8d7f97'
    Add-Type -Path "$here\LocalResources.cs"
    $built = [LocalResources]::Build("$here\recipe.txt", "$GameDir\data.rpf")
    $install = [ordered]@{}
    foreach ($p in $mod.resources.psobject.Properties) {
        if (!$built.ContainsKey($p.Name) -or (Sha $built[$p.Name]) -ne $p.Value) { throw "Resource mismatch: $($p.Name)" }
        $install[$p.Name] = $built[$p.Name]
    }
    foreach ($p in $mod.files.psobject.Properties) {
        $file = "$here/files/$($p.Name)"
        Check-Hash $file $p.Value
        if ($p.Name -eq 'vise-vfs.ini' -and [IO.File]::Exists($ini)) { continue }
        $install[$p.Name] = [IO.File]::ReadAllBytes($file)
    }
    $entries = @()
    foreach ($rel in $install.Keys) {
        $path = Target $rel
        $original = $null
        $hash = Sha $install[$rel]
        [string]$current = if ([IO.File]::Exists($path)) { Sha ([IO.File]::ReadAllBytes($path)) }
        if ($old.ContainsKey($rel)) {
            $original = $old[$rel].original
            if ($current -and $current -ne $old[$rel].hash -and $current -ne $hash -and $current -ne $original) {
                throw "Changed file, back it up and move it before updating: $rel"
            }
        } else { $original = $current }
        $entries += [pscustomobject]@{path=$rel;hash=$hash;original=$original}
        Write-Host "$($hash.Substring(0,12)) $rel"
    }
    foreach ($rel in $old.Keys) { if (!$install.Contains($rel)) { $entries += $old[$rel] } }
    if ($Check) { Write-Host 'Check passed. No runner files changed.'; exit 0 }
    foreach ($item in $entries) {
        if ($item.original -and !$old.ContainsKey($item.path)) {
            $backup = Target "$record/backup/$($item.path).bak"
            Write-Safe $backup ([IO.File]::ReadAllBytes((Target $item.path)))
            Check-Hash $backup $item.original
        }
    }
    $json = ConvertTo-Json -InputObject @($entries)
    Write-Safe $state ([Text.Encoding]::UTF8.GetBytes($json))
    foreach ($rel in $install.Keys) {
        $path = Target $rel
        $hash = Sha $install[$rel]
        if ([IO.File]::Exists($path) -and (Sha ([IO.File]::ReadAllBytes($path))) -eq $hash) { continue }
        Write-Safe $path $install[$rel]
        Check-Hash $path $hash
    }
    Write-Host "Installed $($mod.name)."
} catch {
    Write-Host "Stopped: $($_.Exception.GetBaseException().Message)" -ForegroundColor Red
    exit 1
}

