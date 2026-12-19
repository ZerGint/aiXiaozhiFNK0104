<#
.SYNOPSIS
    Builds the firmware for the Freenove ES3C40P (FNK0104S) or ES3C28P (FNK0104B) board.

.DESCRIPTION
    The firmware is built with ESP-IDF 6.1.0 and the Xtensa GCC 15.2.0 toolchain that PlatformIO installs
    (the combination the published images are built with). The script finds them under your user profile
    (%USERPROFILE%\.platformio) or takes the folders from the parameters below, checks the versions and
    runs scripts/build.py. It only sets variables of its own process; nothing is installed or changed.

    The result is build\xiaozhi.bin. Needs Windows PowerShell 5.1 or PowerShell 7.

.EXAMPLE
    .\build_fnk.ps1                                  # ES3C40P (4.0"), Russian interface
    .\build_fnk.ps1 -Board freenove-fnk0104b -Language en   # ES3C28P (2.8"), English interface
    .\build_fnk.ps1 -Language uk                            # ES3C40P (4.0"), Ukrainian interface
#>
param(
    # freenove-fnk0104s = ES3C40P (4.0" display), freenove-fnk0104b = ES3C28P (2.8" display)
    [ValidateSet('freenove-fnk0104s', 'freenove-fnk0104b')]
    [string]$Board = 'freenove-fnk0104s',
    # Interface language of the image.
    [ValidateSet('ru', 'en', 'th', 'uk')]
    [string]$Language = 'ru',
    # Where the tools are. The defaults are the PlatformIO folders of your user profile.
    [string]$PlatformIoHome = (Join-Path $env:USERPROFILE '.platformio'),
    [string]$IdfPath = '',
    [string]$PythonExe = ''
)

$ErrorActionPreference = 'Stop'
# ESP-IDF idf.py exits early when run from a Git Bash/MSYS environment.
Remove-Item Env:MSYSTEM -ErrorAction SilentlyContinue
Remove-Item Env:MSYS -ErrorAction SilentlyContinue
$project = Split-Path -Parent $MyInvocation.MyCommand.Path
$packages = Join-Path $PlatformIoHome 'packages'
# Fall back to a standalone Espressif installation when PlatformIO is absent.
$espressifTools = if ($env:IDF_TOOLS_PATH) { $env:IDF_TOOLS_PATH } else { 'C:\Espressif\tools' }
$espressifIdf = 'C:\esp\v6.1\esp-idf'
if (-not $IdfPath) {
    if ($env:IDF_PATH) { $IdfPath = $env:IDF_PATH }
    elseif (Test-Path (Join-Path $packages 'framework-espidf')) { $IdfPath = Join-Path $packages 'framework-espidf' }
    elseif (Test-Path $espressifIdf) { $IdfPath = $espressifIdf }
    else { $IdfPath = Join-Path $packages 'framework-espidf' }
}
if (-not $PythonExe) {
    $pioPython = Join-Path $PlatformIoHome 'penv\Scripts\python.exe'
    if (Test-Path $pioPython) { $PythonExe = $pioPython }
    else {
        $espressifPython = Join-Path $env:USERPROFILE '.espressif\python_env\idf6.1_py3.14_env\Scripts\python.exe'
        if (Test-Path $espressifPython) { $PythonExe = $espressifPython }
        else { $PythonExe = $pioPython }
    }
}
$gccDir = Join-Path $packages 'toolchain-xtensa-esp-elf\bin'
if (-not (Test-Path $gccDir)) {
    $gccRoot = Join-Path $espressifTools 'xtensa-esp-elf'
    if (Test-Path $gccRoot) {
        $gccBin = Get-ChildItem $gccRoot -Directory -Filter 'esp-15.2*' -ErrorAction SilentlyContinue | Sort-Object Name -Descending | Select-Object -First 1
        if ($gccBin) { $gccDir = Join-Path $gccBin.FullName 'xtensa-esp-elf\bin' }
    }
}
$cmakeDir = Join-Path $packages 'tool-cmake\bin'
if (-not (Test-Path $cmakeDir)) {
    $cmakeRoot = Join-Path $espressifTools 'cmake'
    if (Test-Path $cmakeRoot) {
        $cmakeVer = Get-ChildItem $cmakeRoot -Directory | Sort-Object Name -Descending | Select-Object -First 1
        if ($cmakeVer) { $cmakeDir = Join-Path $cmakeVer.FullName 'bin' }
    }
}
$ninjaDir = Join-Path $packages 'tool-ninja'
if (-not (Test-Path (Join-Path $ninjaDir 'ninja.exe'))) {
    $ninjaRoot = Join-Path $espressifTools 'ninja'
    if (Test-Path $ninjaRoot) {
        $ninjaVer = Get-ChildItem $ninjaRoot -Directory | Sort-Object Name -Descending | Select-Object -First 1
        if ($ninjaVer) { $ninjaDir = $ninjaVer.FullName }
    }
}

foreach ($path in @($IdfPath, $PythonExe, $gccDir, $cmakeDir, $ninjaDir, (Join-Path $IdfPath 'tools\idf.py'))) {
    if (-not (Test-Path $path)) {
        throw "Not found: $path`nInstall PlatformIO (it downloads ESP-IDF 6.1.0 and the toolchain) or pass -PlatformIoHome / -IdfPath / -PythonExe."
    }
}
$versionFile = Join-Path $IdfPath 'version.txt'
if (Test-Path $versionFile) {
    $version = (Get-Content $versionFile -Raw).Trim()
} else {
    $versionCmake = Join-Path $IdfPath 'tools\cmake\version.cmake'
    if (-not (Test-Path $versionCmake)) { throw "ESP-IDF version file not found in $IdfPath" }
    $versionText = Get-Content $versionCmake -Raw
    $major = [regex]::Match($versionText, 'IDF_VERSION_MAJOR\s+(\d+)').Groups[1].Value
    $minor = [regex]::Match($versionText, 'IDF_VERSION_MINOR\s+(\d+)').Groups[1].Value
    $patch = [regex]::Match($versionText, 'IDF_VERSION_PATCH\s+(\d+)').Groups[1].Value
    $version = "${major}.${minor}.${patch}"
}
if ($version -ne '6.1.0') { throw "ESP-IDF 6.1.0 is expected, found '$version' in $IdfPath" }
$gcc = Join-Path $gccDir 'xtensa-esp-elf-g++.exe'
$gccVersion = (& $gcc --version 2>&1 | Select-Object -First 1)
if ($gccVersion -notmatch '15\.2\.0') { throw "Xtensa GCC 15.2.0 is expected, found: $gccVersion" }
& $PythonExe -c 'import yaml' 2>$null
if ($LASTEXITCODE -ne 0) { throw "The Python environment lacks PyYAML: $PythonExe -m pip install pyyaml" }

$env:IDF_PATH = $IdfPath
$env:IDF_PYTHON_ENV_PATH = Split-Path (Split-Path $PythonExe -Parent) -Parent
$env:ESP_IDF_VERSION = $version
$env:PYTHONUTF8 = '1'
# `git describe --dirty` on a full ESP-IDF worktree can hang on Windows. A missing
# index file makes idf.py's version lookup return quickly (version.cmake fallback).
$env:GIT_INDEX_FILE = Join-Path ([System.IO.Path]::GetTempPath()) 'fnk-build-empty.index'
$env:PATH = "$gccDir;$cmakeDir;$ninjaDir;$(Split-Path $PythonExe -Parent);$env:PATH"

# the build name of main/boards/<board>/config.json and the interface locale
$name = @{ 'freenove-fnk0104s' = 'es3c40p'; 'freenove-fnk0104b' = 'es3c28p' }[$Board]
$locale = @{ 'ru' = 'ru-RU'; 'en' = 'en-US'; 'th' = 'th-TH'; 'uk' = 'uk-UA' }[$Language]

# the build may rewrite dependencies.lock; keep the file as it was
$lock = Join-Path $project 'dependencies.lock'
$lockBackup = Join-Path ([System.IO.Path]::GetTempPath()) "$Board-dependencies.lock.backup"
if (Test-Path $lock) { Copy-Item $lock $lockBackup -Force }
Push-Location $project
try {
    & $PythonExe 'scripts/build.py' $Board '--name' $name '--language' $locale
    if ($LASTEXITCODE -ne 0) { throw "The build failed with exit code $LASTEXITCODE" }
} finally {
    Pop-Location
    if (Test-Path $lockBackup) { Copy-Item $lockBackup $lock -Force }
}
Write-Host "Done ($Board, $name, $locale): $project\build\xiaozhi.bin"
