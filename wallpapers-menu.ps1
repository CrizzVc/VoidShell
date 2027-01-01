param([switch]$Remove, [switch]$Classic)
$ErrorActionPreference = 'Stop'
$bin = Join-Path $PSScriptRoot 'build'
$exe = Join-Path $bin 'VoidShell.exe'
$key = 'HKCU:\Software\Classes\DesktopBackground\shell\VoidShell.Wallpapers'
$command = '"' + $exe + '" --wallpapers'
$package = Get-AppxPackage -Name VoidShell.Wallpapers
if ($Remove -or $Classic) {
    if ($package) { Remove-AppxPackage -Package $package.PackageFullName }
}
function Remove-ClassicMenu {
    if ((Test-Path "$key\command") -and (Get-Item "$key\command").GetValue('') -eq $command) {
        Remove-Item -LiteralPath "$key\command"
        Remove-Item -LiteralPath $key
    }
}
if ($Remove) { Remove-ClassicMenu; return }
if (!(Test-Path -LiteralPath $exe)) { throw 'Compila VoidShell antes de registrar el menu.' }
if ($Classic) {
    New-Item -Path "$key\command" -Force | Out-Null
    Set-Item -LiteralPath $key -Value 'VoidShell Wallpapers'
    Set-ItemProperty -LiteralPath $key -Name Icon -Value 'imageres.dll,-67'
    Set-Item -LiteralPath "$key\command" -Value $command
    (Get-Item "$key\command").GetValue('')
    return
}
if (!(Test-Path (Join-Path $bin 'VoidShellWallpapers.dll'))) { throw 'Falta VoidShellWallpapers.dll' }
$folder = Join-Path $bin 'WallpaperMenu'
New-Item -ItemType Directory -Path $folder -Force | Out-Null
$manifest = Join-Path $folder 'AppxManifest.xml'
Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'src\shell\AppxManifest.xml') -Destination $manifest
Add-Type -AssemblyName System.Drawing
$logo = [System.Drawing.SystemIcons]::Application.ToBitmap()
try { $logo.Save((Join-Path $folder 'Logo.png'), [System.Drawing.Imaging.ImageFormat]::Png) }
finally { $logo.Dispose() }
Add-AppxPackage -Register $manifest -ExternalLocation $bin
Remove-ClassicMenu
Get-AppxPackage -Name VoidShell.Wallpapers | Select-Object Name, Status
