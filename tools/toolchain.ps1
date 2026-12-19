function Resolve-LiquidGlassClang {
    param([string]$Compiler)

    $choices = @($Compiler, $env:LIQUID_GLASS_CLANG)
    $localConfig = Join-Path $PSScriptRoot 'toolchain.local.json'
    foreach ($choice in $choices) {
        if ($choice) {
            $command = Get-Command -Name $choice -CommandType Application -ErrorAction SilentlyContinue | Select-Object -First 1
            if ($command) { return $command.Source }
        }
    }

    if (Test-Path -LiteralPath $localConfig -PathType Leaf) {
        $config = Get-Content -LiteralPath $localConfig -Raw | ConvertFrom-Json -AsHashtable
        if ($config['clang']) {
            $command = Get-Command -Name $config['clang'] -CommandType Application -ErrorAction SilentlyContinue | Select-Object -First 1
            if ($command) { return $command.Source }
        }
    }

    $windhawk = Join-Path $env:ProgramFiles 'Windhawk/Compiler/bin/clang++.exe'
    if (Test-Path -LiteralPath $windhawk -PathType Leaf) { return $windhawk }

    $command = Get-Command -Name 'clang++' -CommandType Application -ErrorAction SilentlyContinue | Select-Object -First 1
    if ($command) { return $command.Source }

    throw 'clang++ not found. Pass -Compiler, set LIQUID_GLASS_CLANG, set "clang" in tools/toolchain.local.json, install Windhawk in Program Files, or put clang++ on PATH.'
}

# Source paths compiled into the binaries (__FILE__, C++/WinRT's source locations) without the build machine's
# folders: the repository becomes "." and the compiler's own folder "toolchain" (2026-12-04: release builds held
# the development PC's repository and compiler paths).
function Get-LiquidGlassPathMapFlags {
    param([Parameter(Mandatory)][string]$Root, [Parameter(Mandatory)][string]$Compiler)
    $maps = [ordered]@{}
    $repo = [IO.Path]::GetFullPath($Root).TrimEnd('\', '/')
    $tools = [IO.Path]::GetFullPath((Split-Path -Parent (Split-Path -Parent $Compiler))).TrimEnd('\', '/')
    foreach ($pair in @(@($repo, '.'), @($tools, 'toolchain'))) {
        foreach ($form in @($pair[0], $pair[0].Replace('\', '/'))) { $maps[$form] = $pair[1] }
    }
    @($maps.Keys | ForEach-Object { "-ffile-prefix-map=$_=$($maps[$_])" })
}

# Reproducible binaries (2026-12-20): lld's /Brepro writes a hash of the output where the link time went (the PE
# timestamp and the build id), so the same commit built with the same compiler gives the same bytes. Before, two builds
# of one commit differed only in those bytes (and the panel in its manifest's line endings, see the panel's build.ps1).
function Get-LiquidGlassReproducibleLinkFlags { @('-Wl,-Xlink=-Brepro') }

# What a release is built with (2026-12-20), for its manifest, its SBOM and its third-party notices: the compiler's
# version, and the versions and licence files of the runtimes the binaries link statically. The compiler is an
# llvm-mingw bundle (Windhawk's, by default); its folder holds the LLVM licence, the MinGW-w64 runtime's notices and
# the C++/WinRT headers.
function Get-LiquidGlassToolchainInfo {
    param([Parameter(Mandatory)][string]$Compiler)
    $root = [IO.Path]::GetFullPath((Split-Path -Parent (Split-Path -Parent $Compiler)))
    $line = (& $Compiler --version 2>&1 | Select-Object -First 1) -join ''
    $clang = if ($line -match 'clang version (\d+\.\d+\.\d+)') { $Matches[1] } else { $null }
    $mingw = $null; $mac = Join-Path $root 'include\_mingw_mac.h'
    if (Test-Path -LiteralPath $mac) {
        $t = Get-Content -LiteralPath $mac -Raw
        if ($t -match '__MINGW64_VERSION_MAJOR (\d+)' ) { $mingw = $Matches[1] }
        if ($mingw -and $t -match '__MINGW64_VERSION_MINOR (\d+)') { $mingw += ".$($Matches[1])" }
        if ($mingw -and $t -match '__MINGW64_VERSION_BUGFIX (\d+)') { $mingw += ".$($Matches[1])" }
    }
    $winrt = $null; $base = Join-Path $root 'include\winrt\base.h'
    if ((Test-Path -LiteralPath $base) -and ((Get-Content -LiteralPath $base -TotalCount 5) -join "`n") -match 'CPPWINRT_VERSION "([^"]+)"') { $winrt = $Matches[1] }
    $windhawk = Join-Path (Split-Path -Parent $root) 'windhawk.exe'
    # The shaders are compiled by the Windows SDK's fxc.exe and embedded: its SDK version is part of the toolchain.
    $fxc = try { if ((Resolve-LiquidGlassFxc) -match '[\\/]bin[\\/](\d+\.\d+\.\d+\.\d+)[\\/]') { $Matches[1] } else { 'unknown' } } catch { $null }
    [ordered]@{
        compiler = $line; clang = $clang; mingw_w64 = $mingw; cppwinrt = $winrt; fxc_sdk = $fxc
        windhawk = if (Test-Path -LiteralPath $windhawk) { (Get-Item -LiteralPath $windhawk).VersionInfo.ProductVersion } else { $null }
        target = 'x86_64-w64-windows-gnu'; link = 'static, /Brepro'
        llvm_license = Join-Path $root 'LICENSE.TXT'
        mingw_notices = Join-Path $root 'x86_64-w64-mingw32\share\mingw32\COPYING.MinGW-w64-runtime.txt'
    }
}

function Resolve-LiquidGlassFxc {
    $sdkBin = Join-Path ${env:ProgramFiles(x86)} 'Windows Kits/10/bin'
    $fxc = Get-ChildItem -LiteralPath $sdkBin -Recurse -File -Filter fxc.exe -ErrorAction SilentlyContinue |
        Where-Object FullName -match '[\\/]x64[\\/]' | Sort-Object FullName | Select-Object -Last 1
    if (!$fxc) { throw "x64 fxc.exe not found under $sdkBin. Install the Windows SDK." }
    return $fxc.FullName
}

function Get-LiquidGlassShaderBuild {
    param([string]$Root, [string]$ReuseDirectory)

    $legacy = Join-Path $Root 'out/verify/technical-validation'
    $directory = Join-Path $Root 'out/build/shader-validation'
    $include = 'shaders/compiled'
    if ($ReuseDirectory) {
        $directory = (Resolve-Path -LiteralPath $ReuseDirectory).Path
        if (Test-Path -LiteralPath (Join-Path $directory 'liquid-glass/shaders/compiled') -PathType Container) {
            $include = 'liquid-glass/shaders/compiled'
        }
    } elseif (Test-Path -LiteralPath (Join-Path $legacy 'CMakeCache.txt') -PathType Leaf) {
        $directory = $legacy
        $include = 'liquid-glass/shaders/compiled'
    }
    return [pscustomobject]@{
        Directory = $directory
        Include = Join-Path $directory $include
        Cache = Join-Path $directory 'CMakeCache.txt'
    }
}

function Get-LiquidGlassShaderFxc {
    param([string]$Cache)

    # The preset sets LIQUID_GLASS_FXC_EXECUTABLE. Older builds cache FXC_EXECUTABLE.
    foreach ($key in 'LIQUID_GLASS_FXC_EXECUTABLE', 'FXC_EXECUTABLE') {
        $entry = Select-String -LiteralPath $Cache -Pattern "^$($key):FILEPATH=(.+)$"
        if (!$entry) { continue }
        $fxc = $entry.Matches[0].Groups[1].Value
        if (Test-Path -LiteralPath $fxc -PathType Leaf) { return $fxc }

        # The SDK may have moved. Keep the SDK version used by the shader build.
        $version = Split-Path (Split-Path (Split-Path $fxc)) -Leaf
        $moved = Join-Path ${env:ProgramFiles(x86)} "Windows Kits/10/bin/$version/x64/fxc.exe"
        if (Test-Path -LiteralPath $moved -PathType Leaf) { return $moved }
        throw "fxc not found: $fxc"
    }
    throw "FXC_EXECUTABLE missing from $Cache"
}
