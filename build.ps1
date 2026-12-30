param(
    [ValidateSet("Debug", "Release", "RelWithDebInfo")]
    [string]$Config = "Release",
    [switch]$Clean
)

$ErrorActionPreference = "Stop"

$vsPaths = @(
    "C:\Program Files\Microsoft Visual Studio\2022\Community",
    "C:\Program Files\Microsoft Visual Studio\2022\Professional",
    "C:\Program Files\Microsoft Visual Studio\2022\Enterprise",
    "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools",
    "C:\Program Files\Microsoft Visual Studio\2022\BuildTools",
    "C:\Program Files (x86)\Microsoft Visual Studio\2019\Community",
    "C:\Program Files (x86)\Microsoft Visual Studio\2019\Professional",
    "C:\Program Files (x86)\Microsoft Visual Studio\2019\Enterprise",
    "C:\Program Files (x86)\Microsoft Visual Studio\2019\BuildTools"
)

$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
if (Test-Path $vswhere) {
    $detected = & $vswhere -all -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath 2>$null
    if ($detected) {
        $vsPaths = @($detected) + $vsPaths
    }
}

$vsRoot = $vsPaths | Where-Object { $_ -and (Test-Path (Join-Path $_ "VC\Auxiliary\Build\vcvars64.bat")) } | Select-Object -First 1
if (-not $vsRoot) {
    throw "No se encontró Visual Studio (2022 o 2019) con vcvars64.bat. Instala el workload 'Desarrollo para el escritorio con C++'."
}

$vcvars = Join-Path $vsRoot "VC\Auxiliary\Build\vcvars64.bat"
$cmake  = Join-Path $vsRoot "Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe"
if (-not (Test-Path $cmake)) {
    $cmakeCmd = Get-Command cmake -ErrorAction SilentlyContinue
    if (-not $cmakeCmd) { throw "No se encontró cmake.exe en Visual Studio ni en PATH." }
    $cmake = $cmakeCmd.Source
}
$ninja  = Join-Path $vsRoot "Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja\ninja.exe"
if (-not (Test-Path $ninja)) {
    $ninjaCmd = Get-Command ninja -ErrorAction SilentlyContinue
    if (-not $ninjaCmd) { throw "No se encontró ninja.exe en Visual Studio ni en PATH." }
    $ninja = $ninjaCmd.Source
}

$buildDir = Join-Path $PSScriptRoot "build"
if ($Clean -and (Test-Path $buildDir)) {
    Remove-Item -Recurse -Force $buildDir
}

$extraArgs = ""
if ($Config -eq "Release") {
    $extraArgs = "-DCMAKE_TRY_COMPILE_CONFIGURATION=Release"
}

$cmdLine = "`"$vcvars`" >nul && `"$cmake`" -S `"$PSScriptRoot`" -B `"$buildDir`" -G Ninja -DCMAKE_BUILD_TYPE=$Config -DCMAKE_POLICY_DEFAULT_CMP0141=NEW $extraArgs -DCMAKE_MAKE_PROGRAM=`"$ninja`" && `"$cmake`" --build `"$buildDir`" --config $Config"
cmd.exe /c $cmdLine
if ($LASTEXITCODE -ne 0) {
    throw "Error de compilación (exit code $LASTEXITCODE)."
}

Write-Host "Compilación completada: $buildDir\VoidShell.exe" -ForegroundColor Green
