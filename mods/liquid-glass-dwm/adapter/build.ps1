# Builds the DWM adapter and its launcher into out/m6/build/<stamp>/ with the project's clang (MinGW target).
[CmdletBinding()]
param([string]$Compiler,
      [string[]]$FakeDefines=@(),   # extra fxc defines for fake_ps only, e.g. LG_DEBUG_CLAMP=1 (debug builds)
      [ValidateRange(0,13)][int]$FrameSlot=12,   # the glass shaders' GlassFrame constant buffer slot (b<n>), in the shaders and the adapter
      # M6 S6's test switch: udwm.dll taken as changed, on disk (the launcher refuses before attaching) or in memory
      # (the adapter refuses and unloads itself). Such a build is never installed: pin-test.txt in it says so.
      [ValidateSet('','disk','memory')][string]$PinTest='')
$ErrorActionPreference='Stop'
$root=(Resolve-Path (Join-Path $PSScriptRoot '../../..')).Path
. (Join-Path $root 'tools/toolchain.ps1')
$Compiler = Resolve-LiquidGlassClang $Compiler
$out=Join-Path $root ('out/m6/build/'+(Get-Date -Format 'yyyyMMdd-HHmmss')+$(if($PinTest){"-pintest-$PinTest"}))
New-Item -ItemType Directory -Force $out | Out-Null
$pinDefine=@(); if($PinTest){ $pinDefine=@("-DLG_PIN_TEST=$(if($PinTest -eq 'disk'){1}else{2})"); Set-Content (Join-Path $out 'pin-test.txt') "udwm.dll taken as changed ($PinTest): a test build, never to be installed" }
# Test shaders, compiled to headers in the build folder (ps_4_0, the profile of DWM's own linked shaders).
$fxc=Resolve-LiquidGlassFxc
& $fxc /nologo /Ges /WX /O3 /T ps_4_0 /E main /Vn lg_swap_test_ps /Fh (Join-Path $out 'swap_test_ps.hpp') (Join-Path $PSScriptRoot 'swap_test_ps.hlsl') | Out-Null
if($LASTEXITCODE){ throw 'test shader build failed' }
& $fxc /nologo /Ges /WX /O3 /T ps_4_0 /E main /D LG_FRAME_SLOT=b$FrameSlot /Vn lg_glass_ps /Fh (Join-Path $out 'glass_ps.hpp') (Join-Path $PSScriptRoot 'glass_ps.hlsl') | Out-Null
if($LASTEXITCODE){ throw 'glass shader build failed' }
& $fxc /nologo /Ges /WX /O3 /T ps_4_0 /E main /D LG_FAKE=1 /D LG_FRAME_SLOT=b$FrameSlot @($FakeDefines | ForEach-Object { '/D'; $_ }) /Vn lg_fake_ps /Fh (Join-Path $out 'fake_ps.hpp') (Join-Path $PSScriptRoot 'glass_ps.hlsl') | Out-Null
if($LASTEXITCODE){ throw 'fake glass shader build failed' }
& $fxc /nologo /Ges /WX /O3 /T ps_4_0 /E main /Vn lg_clear_ps /Fh (Join-Path $out 'clear_ps.hpp') (Join-Path $PSScriptRoot 'clear_ps.hlsl') | Out-Null
if($LASTEXITCODE){ throw 'clear shader build failed' }
$flags=@('--target=x86_64-w64-windows-gnu','-std=c++23','-O2','-Wall','-Wextra','-Werror','-static','-DNOMINMAX','-DUNICODE','-D_UNICODE')+(Get-LiquidGlassPathMapFlags -Root $root -Compiler $Compiler)+(Get-LiquidGlassReproducibleLinkFlags)
& $Compiler @flags @pinDefine "-DLG_FRAME_SLOT_INDEX=$FrameSlot" ('-I'+$out) -shared (Join-Path $PSScriptRoot 'adapter.cpp') -o (Join-Path $out 'lg_dwm_adapter.dll') -ladvapi32 -ldwmapi
if($LASTEXITCODE){ throw 'adapter build failed' }
& $Compiler @flags @pinDefine -municode (Join-Path $PSScriptRoot 'launcher.cpp') -o (Join-Path $out 'lg_dwm_launcher.exe') -ladvapi32 -lbcrypt -lwevtapi
if($LASTEXITCODE){ throw 'launcher build failed' }
& $Compiler @flags -municode -mwindows (Join-Path $PSScriptRoot 'backdrop_helper.cpp') -o (Join-Path $out 'lg_backdrop_helper.exe') -ldwmapi -lshell32 -ldxgi
if($LASTEXITCODE){ throw 'backdrop helper build failed' }
Get-ChildItem $out -File | ForEach-Object { '{0}  {1:N0} KB  {2}' -f $_.Name,($_.Length/1KB),(Get-FileHash $_.FullName).Hash.Substring(0,12) }
$out
