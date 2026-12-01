[CmdletBinding(DefaultParameterSetName='Local')]
param(
    [string]$MakeAppx,
    [Parameter(Mandatory,ParameterSetName='Store')][string]$IdentityName,
    [Parameter(Mandatory,ParameterSetName='Store')][string]$Publisher,
    [Parameter(Mandatory,ParameterSetName='Store')][string]$PublisherDisplayName
)
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot
if (!$MakeAppx) {
    $tool = Get-Command makeappx.exe -ErrorAction SilentlyContinue
    if ($tool) { $MakeAppx = $tool.Source }
    else {
        $tools = @(Get-ChildItem "${env:ProgramFiles(x86)}\Windows Kits\10\bin\*\x64\makeappx.exe" -ErrorAction SilentlyContinue)
        if (!$tools.Count) { throw 'Install Windows SDK or pass -MakeAppx <path-to-x64-makeappx.exe>.' }
        $MakeAppx = ($tools | Sort-Object { [version]$_.Directory.Parent.Name } -Descending | Select-Object -First 1).FullName
    }
}
$MakeAppx = (Get-Item -LiteralPath $MakeAppx).FullName
$flavor = if ($PSCmdlet.ParameterSetName -eq 'Store') {'store'} else {'local-preview'}
$output = New-Item -Force -ItemType Directory -Path (Join-Path $root 'build\msix')
$run = New-Item -ItemType Directory -Path (Join-Path $output.FullName ([guid]::NewGuid().ToString('N')))
$src = New-Item -ItemType Directory -Path (Join-Path $run.FullName 'src')
$stage = New-Item -ItemType Directory -Path (Join-Path $run.FullName 'stage')
$assets = New-Item -ItemType Directory -Path (Join-Path $stage.FullName 'Assets')
foreach ($file in 'main.cpp','settings_ui.inc','wheel_motion.h','ui_language.h','resource.h','speed-roll.rc','speed roll.ico','build.ps1') {
    Copy-Item -LiteralPath (Join-Path $root $file) -Destination $src.FullName
}
& (Join-Path $src.FullName 'build.ps1') -RuntimeDir $stage.FullName
if ($LASTEXITCODE) { throw 'Native build failed.' }
$exe = Get-Item -LiteralPath (Join-Path $stage.FullName 'speed roll.exe')
$bytes = [IO.File]::ReadAllBytes($exe.FullName)
if ([BitConverter]::ToUInt16($bytes, [BitConverter]::ToInt32($bytes,60)+4) -ne 0x8664) { throw 'Expected an x64 executable.' }

[xml]$manifest = Get-Content -Raw -Encoding UTF8 -LiteralPath (Join-Path $PSScriptRoot 'AppxManifest.xml')
$id = $manifest.Package.Identity
if ($flavor -eq 'store') {
    if ($IdentityName -eq $id.Name -or $Publisher -eq $id.Publisher) { throw 'Use your reserved Partner Center identity.' }
    $id.SetAttribute('Name',$IdentityName)
    $id.SetAttribute('Publisher',$Publisher)
    $manifest.Package.Properties.PublisherDisplayName = $PublisherDisplayName
}
$version = [version]$exe.VersionInfo.FileVersion
if ($version.Revision -ne 0) {throw 'The Store reserves the fourth version component.'}
$id.SetAttribute('Version',$version.ToString())
$manifest.Save((Join-Path $stage.FullName 'AppxManifest.xml'))
Add-Type -AssemblyName System.Drawing
foreach ($asset in @(@('StoreLogo',50),@('Square44x44Logo',44),@('Square150x150Logo',150))) {
    $size = [int]$asset[1]
    $icon = [Drawing.Icon]::new((Join-Path $src.FullName 'speed roll.ico'),256,256)
    $source = $icon.ToBitmap()
    $bmp = [Drawing.Bitmap]::new($size,$size)
    $g = [Drawing.Graphics]::FromImage($bmp)
    try {
        $g.InterpolationMode = [Drawing.Drawing2D.InterpolationMode]::HighQualityBicubic
        $g.DrawImage($source,0,0,$size,$size)
        $bmp.Save((Join-Path $assets.FullName ($asset[0]+'.png')),[Drawing.Imaging.ImageFormat]::Png)
    } finally { $g.Dispose(); $bmp.Dispose(); $source.Dispose(); $icon.Dispose() }
}
$name = "speed-roll-$version-x64-$flavor.msix"
$package = Join-Path $run.FullName $name
& $MakeAppx pack /d $stage.FullName /p $package /o
if ($LASTEXITCODE) { throw 'MSIX validation or packaging failed.' }
$unpacked = Join-Path $run.FullName 'unpacked'
& $MakeAppx unpack /p $package /d $unpacked /o
if ($LASTEXITCODE) { throw 'MSIX unpack failed.' }
foreach ($entry in Get-ChildItem -File -Recurse -LiteralPath $stage.FullName) {
    $relative = $entry.FullName.Substring($stage.FullName.Length+1)
    if ((Get-FileHash -LiteralPath $entry.FullName).Hash -ne (Get-FileHash -LiteralPath (Join-Path $unpacked $relative)).Hash) {
        throw "MSIX payload mismatch: $relative"
    }
}
Copy-Item -LiteralPath $package -Destination $output.FullName -Force
if ($flavor -eq 'local-preview') {
    $portable = New-Item -ItemType Directory -Force -Path (Join-Path $output.FullName 'portable')
    Copy-Item -LiteralPath $exe.FullName -Destination $portable.FullName -Force
}
Write-Host "Unsigned MSIX: $(Join-Path $output.FullName $name)"
