[CmdletBinding()]
param([string]$Compiler,[switch]$OwnedTest,[ValidateRange(0,2)][int]$LitLog,[switch]$Profile,[switch]$LatestCapture,[switch]$PendingFrame,[switch]$DualDisplay,[switch]$AutoHide,[switch]$HighRefresh,[switch]$CreditShadow,[switch]$CreditLive,[switch]$CreditNative,[switch]$ItemCacheTest,[switch]$DeviceCensusTest,[switch]$ProductionItemProbe,[switch]$NoDebugLayer,[switch]$StaticSourceAblation,[switch]$DrawingAblation,[switch]$FreezeDrawing,[string]$ReuseShaderDirectory,[switch]$CaptureVisible,[switch]$SubscribeOnly,[switch]$SubscribeLookup,[switch]$EarlyUnadvise,[switch]$ReleaseDiagnostics,[switch]$ClassicGlass,[switch]$TreeDump,[switch]$KeepDiagnostics,[switch]$RemoteReview,[switch]$Locator,[switch]$Flyouts,[switch]$OwnerDetectors,[switch]$NoLocalDetectors,[switch]$InputSurvey,[switch]$InputAdmissionTest,[switch]$AdmissionProbe,[switch]$InventoryFaultTest,[ValidateSet('','winx','osd','snap_layouts','snap_assist','tooltips','context_menus','explorer_tooltips','explorer_windows')][string]$ExplorerAdmissionTest='',[ValidateSet('','winx','osd','snap_layouts','snap_assist','tooltips','context_menus','explorer_tooltips','explorer_windows')][string[]]$ExplorerFaultTest=@(),[int]$SnapSettleTest=0,[switch]$ChromeStripTest,[switch]$TickCensus,[switch]$LoopProbe,[switch]$NoQuiet)
$ErrorActionPreference='Stop'
# Memory pilot: subscribe-only TAP never activates the glass; release native alone.
if($SubscribeLookup -and !$SubscribeOnly){throw 'SubscribeLookup requires SubscribeOnly'}
if($ReleaseDiagnostics -and !$EarlyUnadvise){throw 'ReleaseDiagnostics requires EarlyUnadvise'}
if($EarlyUnadvise -and (!$NoDebugLayer -or $SubscribeLookup -or $OwnedTest -or $Profile -or $LatestCapture -or $PendingFrame -or $DualDisplay -or $AutoHide -or $HighRefresh -or $CreditShadow -or $CreditLive -or $CreditNative -or $ItemCacheTest -or $DeviceCensusTest -or $ProductionItemProbe -or $StaticSourceAblation -or $DrawingAblation -or $CaptureVisible)){throw 'EarlyUnadvise is a release native memory pilot alone'}
if($SubscribeOnly -and (!$NoDebugLayer -or $OwnedTest -or $Profile -or $LatestCapture -or $PendingFrame -or $DualDisplay -or $AutoHide -or $HighRefresh -or $CreditShadow -or $CreditLive -or $CreditNative -or $ItemCacheTest -or $DeviceCensusTest -or $ProductionItemProbe -or $StaticSourceAblation -or $DrawingAblation -or $CaptureVisible)){throw 'SubscribeOnly requires release native alone'}
if($DrawingAblation -and (!$StaticSourceAblation -or !$NoDebugLayer)){throw 'Drawing ablation requires release static source'}
if($FreezeDrawing -and !$DrawingAblation){throw 'FreezeDrawing requires DrawingAblation'}
# Remote-review only: a synthetic static source never samples the screen, so the
# taskbar may stay capture-visible without self-sampling feedback.
if($CaptureVisible -and (!$StaticSourceAblation -or $DrawingAblation)){throw 'CaptureVisible requires StaticSourceAblation alone'}
if($ReuseShaderDirectory -and !$DrawingAblation){throw 'Shader reuse override restricted to drawing ablation'}
if($StaticSourceAblation -and (!$NoDebugLayer -or $OwnedTest -or $Profile -or $LatestCapture -or $PendingFrame -or $DualDisplay -or $AutoHide -or $HighRefresh -or $CreditShadow -or $CreditLive -or $CreditNative -or $ItemCacheTest -or $DeviceCensusTest -or $ProductionItemProbe)){throw 'Static source requires release native alone'}
if($NoDebugLayer -and $DeviceCensusTest){throw 'DeviceCensusTest requires debug diagnostics; not a native cleanup path'}
if($ProductionItemProbe -and (!$OwnedTest -or !$ItemCacheTest -or $DeviceCensusTest)){throw 'ProductionItemProbe requires owned item telemetry alone'}
if($DeviceCensusTest -and (!$OwnedTest -or !$ItemCacheTest)){throw 'DeviceCensusTest requires OwnedTest and ItemCacheTest'}
if($CreditNative -and (!$Profile -or !$HighRefresh -or !$CreditShadow -or $CreditLive -or $PendingFrame)){throw 'CreditNative requires Profile HighRefresh CreditShadow without other candidates'}
if($CreditLive -and (!$OwnedTest -or !$Profile -or !$HighRefresh -or !$CreditShadow -or $PendingFrame)){throw 'CreditLive requires OwnedTest Profile HighRefresh CreditShadow without PendingFrame'}
if($CreditShadow -and ((!$OwnedTest -and !$CreditNative) -or !$Profile -or !$HighRefresh)){throw 'CreditShadow requires OwnedTest Profile HighRefresh'}
if($HighRefresh -and (!$Profile -or $DualDisplay -or $AutoHide -or $LatestCapture)){throw 'HighRefresh requires a single-display Profile build with first-valid capture'}
if($AutoHide -and ($DualDisplay -or $Profile)){throw 'Auto-hide pilot requires a single-display, unprofiled build'}
if($LatestCapture -and !$Profile){throw 'LatestCapture is experimental and requires Profile'}
if($PendingFrame -and !$Profile){throw 'PendingFrame is experimental and requires Profile'}
$root=(Resolve-Path (Join-Path $PSScriptRoot '../../..')).Path
. (Join-Path $root 'tools/toolchain.ps1')
$Compiler = Resolve-LiquidGlassClang $Compiler
if($ItemCacheTest) {
    if(!$OwnedTest -or $Profile -or $LatestCapture -or $PendingFrame -or $DualDisplay -or $AutoHide -or $HighRefresh -or $CreditShadow -or $CreditLive -or $CreditNative) {
        throw 'ItemCacheTest requires OwnedTest alone; native and other candidate outputs are forbidden'
    }
    $candidateFamily=if($DeviceCensusTest){'runtime-device-census'}else{'runtime-item-cache'}
    $candidate=Join-Path $root ('out/verify/'+$candidateFamily+'/'+[DateTime]::UtcNow.ToString('yyyyMMdd-HHmmss-fff'))
    if(Test-Path -LiteralPath $candidate){throw 'Fresh candidate directory required'}
    [IO.Directory]::CreateDirectory($candidate)|Out-Null
    $candidateCompiler=$Compiler
    $candidateShader=Get-LiquidGlassShaderBuild -Root $root
    $candidateHeaders=$candidateShader.Include
    if(!(Test-Path -LiteralPath (Join-Path $candidateHeaders 'liquid_glass_ps.embedded.hpp'))){throw 'Existing shader build required; candidate never rebuilds shared shader inputs'}
    $candidateCache=$candidateShader.Cache
    $candidateFxc=Get-LiquidGlassShaderFxc -Cache $candidateCache
    & $candidateFxc /nologo /Ges /WX /O3 /T ps_5_0 /E main /Vn backdrop_domain_ps /Fh (Join-Path $candidate 'backdrop_domain_ps.hpp') (Join-Path $PSScriptRoot 'backdrop_domain_ps.hlsl')
    if($LASTEXITCODE -ne 0){throw 'Candidate backdrop shader failed'}
    foreach($optical in 'optical_bake_ps','optical_glass_ps'){& $candidateFxc /nologo /Ges /WX /O3 /T ps_5_0 /E main /Vn $optical /Fh (Join-Path $candidate "$optical.hpp") (Join-Path $PSScriptRoot "$optical.hlsl");if($LASTEXITCODE -ne 0){throw "Candidate optical shader $optical failed"}}
    & $candidateFxc /nologo /Ges /WX /O3 /T cs_5_0 /E main /Vn content_check_cs /Fh (Join-Path $candidate 'content_check_cs.hpp') (Join-Path $PSScriptRoot 'content_check_cs.hlsl')
    if($LASTEXITCODE -ne 0){throw 'Candidate content check shader failed'}
    $candidateSources=@('src/renderer/platform/windows/d3d11_backend.cpp','src/renderer/platform/windows/d3d11_graph.cpp','src/renderer/platform/windows/embedded_shaders.cpp','src/core/material.cpp','src/renderer/surface_field.cpp','mods/liquid-glass-taskbar/src/surface_model.cpp')|ForEach-Object {Join-Path $root $_}
    $candidateInputs=@($candidateSources)+@($candidateCompiler,$candidateFxc,$candidateCache,$PSCommandPath,
        (Join-Path $PSScriptRoot 'runtime_diagnostics.cpp'),(Join-Path $PSScriptRoot 'exports.def'),(Join-Path $PSScriptRoot 'session_host.cpp'),
        (Join-Path $PSScriptRoot 'backdrop_domain_ps.hlsl'),(Join-Path $candidate 'backdrop_domain_ps.hpp'))
    foreach($candidateDirectory in @('include','mods/liquid-glass-taskbar/include','mods/liquid-glass-taskbar/runtime')) {
        $candidateInputs+=@(Get-ChildItem -LiteralPath (Join-Path $root $candidateDirectory) -Recurse -File -Filter '*.hpp'|ForEach-Object FullName)
    }
    $candidateInputs+=@(Get-ChildItem -LiteralPath $candidateHeaders -File|ForEach-Object FullName)
    # Runtime diagnostics also includes these project helpers outside runtime/.
    $candidateInputs+=@((Join-Path $PSScriptRoot '../visual_element_strings.hpp'),(Join-Path $PSScriptRoot '../xaml_host_identity.hpp'))
    $candidateObjects=@()
    if($DeviceCensusTest) {
        $censusHelper=Join-Path $PSScriptRoot '../experiments/backdrop-source/d3d11_live_object_audit.hpp'
        $censusBridge=Join-Path $PSScriptRoot '../experiments/backdrop-source/d3d11_live_object_audit.c'
        $censusObject=Join-Path $candidate 'runtime_device_census_bridge.o'
        & $candidateCompiler --target=x86_64-w64-windows-gnu -x c -std=c11 -O2 -Wall -Wextra -Werror -c -DLgOwnedReportLiveD3DObjects=LgOwnedRuntimeRawD3DReport $censusBridge -o $censusObject 2>&1|Tee-Object -FilePath (Join-Path $candidate 'bridge-compile.log')
        if($LASTEXITCODE -ne 0){throw 'Runtime census C11 bridge compile failed'}
        $candidateObjects+=@($censusObject); $candidateInputs+=@($censusHelper,$censusBridge,$censusObject)
    }
    $candidatePins=@($candidateInputs|ForEach-Object {(Resolve-Path -LiteralPath $_).Path}|Sort-Object -Unique|ForEach-Object {Get-FileHash -LiteralPath $_|Select-Object Path,Hash})
    $candidatePins|ConvertTo-Json -Depth 4|Set-Content -LiteralPath (Join-Path $candidate 'inputs.json')
    $candidateFlags=@('--target=x86_64-w64-windows-gnu','-std=c++23','-O2','-Wall','-Wextra','-Werror','-static','-D_DEBUG','-DNOMINMAX','-DLG_RUNTIME_OWNED_TEST','-DLG_RUNTIME_ITEM_CACHE_TEST',
        ('-I'+(Join-Path $root 'include')),('-I'+(Join-Path $root 'mods/liquid-glass-taskbar/include')),('-I'+$candidateHeaders),('-I'+$candidate))
    if($NoDebugLayer){$candidateFlags=@($candidateFlags|Where-Object {$_ -ne '-D_DEBUG'})}
    if($ProductionItemProbe){$candidateFlags+='-DLG_RUNTIME_PRODUCTION_ITEM_PROBE'}
    if($DeviceCensusTest){$candidateFlags+='-DLG_RUNTIME_DEVICE_CENSUS_TEST'}
    $candidateDll=Join-Path $candidate 'owned_runtime.dll'
    & $candidateCompiler @candidateFlags -shared (Join-Path $PSScriptRoot 'runtime_diagnostics.cpp') (Join-Path $PSScriptRoot 'exports.def') @candidateSources @candidateObjects -o $candidateDll -ld3d11 -ldxgi -ldcomp -ldwmapi -lcomctl32 -lkernel32 -lwindowsapp -lole32 -loleaut32 -luuid -luser32 -lshell32 -lwtsapi32 2>&1|Tee-Object -FilePath (Join-Path $candidate 'compile.log')
    if($LASTEXITCODE -ne 0){throw 'Owned item cache candidate compile failed'}
    & $candidateCompiler --target=x86_64-w64-windows-gnu -std=c++23 -O2 -Wall -Wextra -Werror -static -municode (Join-Path $PSScriptRoot 'session_host.cpp') -o (Join-Path $candidate 'session_host.exe') -lole32 -luser32 -ladvapi32 -lbcrypt -lshell32 2>&1|Tee-Object -FilePath (Join-Path $candidate 'host-compile.log')
    if($LASTEXITCODE -ne 0){throw 'Candidate session host compile failed'}
    foreach($pin in $candidatePins){if((Get-FileHash -LiteralPath $pin.Path).Hash -cne $pin.Hash){throw 'Candidate input changed during build'}}
    [ordered]@{mode=$(if($ProductionItemProbe){'OWNED_PRODUCTION_ITEM_POLICY'}elseif($DeviceCensusTest){'OWNED_RUNTIME_DEVICE_CENSUS'}else{'OWNED_RUNTIME_ITEM_CACHE_CANDIDATE'});production_item_policy=[bool]$ProductionItemProbe;owned_only=$true;item_cache_test=$true;item_cache_schema=1;item_cache_stats_size=456;
        debug_layer_requested=(!$NoDebugLayer);device_census_test=[bool]$DeviceCensusTest;device_census_schema=$(if($DeviceCensusTest){1}else{0});census_report_scope='APP_D3D_REPORT_WINDOW_ONLY';
        device_census_idle_schema=$(if($DeviceCensusTest){1}else{0});device_census_idle_export=$(if($DeviceCensusTest){'OwnedRuntimeReportDeviceCensusWithIdle'}else{''});
        item_cache_policies=@('fresh-request','runtime-reuse');dll=$candidateDll;dll_sha256=(Get-FileHash -LiteralPath $candidateDll).Hash;
        runtime_executed=$false;native_dll_emitted=$false;channel_version=4;memory_acceptance='NOT_TESTED';
        input_scope='PROJECT_HEADER_SUPERSET_GENERATED_SHADERS_TOOLS_SDK_HEADERS_NOT_PINNED'}|ConvertTo-Json|Set-Content -LiteralPath (Join-Path $candidate 'build.json')
    Write-Output "BUILD PASS: $candidate (OWNED ONLY; runtime NOT RUN)"
    return
}
$output=Join-Path $root ('out/verify/taskbar-runtime/'+[DateTime]::UtcNow.ToString('yyyyMMdd-HHmmss-fff'))
New-Item -ItemType Directory -Force $output | Out-Null
$shader=Get-LiquidGlassShaderBuild -Root $root -ReuseDirectory $ReuseShaderDirectory
if($ReuseShaderDirectory){
    if(!(Test-Path -LiteralPath (Join-Path $shader.Include 'liquid_glass_ps.embedded.hpp') -PathType Leaf)){throw 'Existing shaders required'}
}else{
    if(!(Test-Path -LiteralPath $shader.Cache -PathType Leaf)){
        $sdkFxc=Resolve-LiquidGlassFxc
        & cmake -S $root --preset shader-validation "-DCMAKE_CXX_COMPILER=$Compiler" "-DCMAKE_CXX_COMPILER_TARGET=x86_64-w64-windows-gnu" "-DLIQUID_GLASS_FXC_EXECUTABLE=$sdkFxc"
        if($LASTEXITCODE -ne 0){throw 'Shader configuration failed'}
    }
    & cmake --build $shader.Directory --target liquid_glass_shaders -j 4
    if($LASTEXITCODE -ne 0){throw 'Shader build failed'}
}
$fxc=Get-LiquidGlassShaderFxc -Cache $shader.Cache
& $fxc /nologo /Ges /WX /O3 /T ps_5_0 /E main /Vn backdrop_domain_ps /Fh (Join-Path $output 'backdrop_domain_ps.hpp') (Join-Path $PSScriptRoot 'backdrop_domain_ps.hlsl')
if($LASTEXITCODE -ne 0){throw 'Backdrop domain shader failed'}
foreach($optical in 'optical_bake_ps','optical_glass_ps'){
    & $fxc /nologo /Ges /WX /O3 /T ps_5_0 /E main /Vn $optical /Fh (Join-Path $output "$optical.hpp") (Join-Path $PSScriptRoot "$optical.hlsl")
    if($LASTEXITCODE -ne 0){throw "Optical shader $optical failed"}
}
# Quiet drawing (2026-12-06): the compute shader that tells a new backdrop picture from the one last drawn.
& $fxc /nologo /Ges /WX /O3 /T cs_5_0 /E main /Vn content_check_cs /Fh (Join-Path $output 'content_check_cs.hpp') (Join-Path $PSScriptRoot 'content_check_cs.hlsl')
if($LASTEXITCODE -ne 0){throw 'Content check shader failed'}
$common=@('--target=x86_64-w64-windows-gnu','-std=c++23','-O2','-Wall','-Wextra','-Werror','-static')+(Get-LiquidGlassPathMapFlags -Root $root -Compiler $Compiler)+(Get-LiquidGlassReproducibleLinkFlags)
if($DrawingAblation){$common+='-DLG_RUNTIME_DRAWING_ABLATION'}
if($FreezeDrawing){$common+='-DLG_RUNTIME_FREEZE_DRAWING'}
if($StaticSourceAblation){$common+='-DLG_RUNTIME_STATIC_SOURCE_ABLATION'}
if($CaptureVisible){$common+='-DLG_RUNTIME_CAPTURE_VISIBLE'}
# Remote review: the backdrop is captured once and frozen, then the taskbar is capture-visible.
if($RemoteReview){if($CaptureVisible -or $StaticSourceAblation -or $OwnedTest -or $Profile -or $DualDisplay -or $AutoHide -or $HighRefresh -or $ClassicGlass){throw 'RemoteReview is a variant of the default build alone'};$common+='-DLG_RUNTIME_REMOTE_REVIEW'}
if($Locator -or $Flyouts){$common+='-DLG_RUNTIME_LOCATOR'}
# Experimental: glass behind the tray overflow flyout (uses the locator and device slot 1).
if($Flyouts){if($DualDisplay -or $OwnedTest -or $ClassicGlass -or $KeepDiagnostics -or $StaticSourceAblation){throw 'Flyouts is a variant of the default build'};$common+='-DLG_RUNTIME_FLYOUTS'}
# Local streaming detectors, never in a release (capture_watch.hpp): when the git-ignored
# streaming_detectors.local.hpp sits beside this script, every build includes it, so no switch has to
# be remembered (2026-12-04: the builds from 2026-12-02 on were made without the old -OwnerDetectors
# switch and had lost them). Links WinHTTP and PDH. -NoLocalDetectors leaves the file out (the release
# build); -OwnerDetectors now only insists that it is built in.
$localDetectors=Test-Path -LiteralPath (Join-Path $PSScriptRoot 'streaming_detectors.local.hpp')
$useLocalDetectors=$localDetectors -and !$NoLocalDetectors
if($OwnerDetectors -and !$useLocalDetectors){throw '-OwnerDetectors needs streaming_detectors.local.hpp beside build.ps1, and no -NoLocalDetectors'}
$ownerLibs=@()
if($useLocalDetectors){$common+='-DLG_RUNTIME_LOCAL_DETECTORS';$ownerLibs=@('-lwinhttp','-lpdh')}
# M4 S6 survey only: the keyboard-layout switcher's XAML, read once per session through one locator
# connection at its first opening (flyout_surface.hpp survey_input, runtime_diagnostics.cpp).
if($InputSurvey){if(!$Flyouts){throw 'InputSurvey requires Flyouts'};$common+='-DLG_RUNTIME_INPUT_SURVEY'}
# M4 S6/S7: the keyboard-layout switcher's glass, caught on its own thread by an in-context window-event
# hook (flyout_surface.hpp lg_input), is part of -Flyouts; the hook goes in only while InputSwitch.dll,
# TextInput.dll and TextInputCommon.dll match their pinned hashes (it links bcrypt for them).
# -InputAdmissionTest (test only): one pinned hash is treated as changed, so the switcher stays native.
$inputLibs=@()
if($Flyouts){$common+='-DLG_RUNTIME_INPUT_HOOK';$inputLibs=@('-lbcrypt')}
if($InputAdmissionTest){if(!$Flyouts){throw 'InputAdmissionTest requires Flyouts'};$common+='-DLG_RUNTIME_INPUT_ADMISSION_TEST'}
# M5 S5 (test only): the Explorer surfaces as families (explorer_surfaces.hpp). -ExplorerAdmissionTest FAMILY
# treats that family's first pinned module as changed (it stays native, the others run);
# -ExplorerFaultTest FAMILY[,FAMILY] makes every surface of those families fault at its first tick.
$explorerFamilies=@('winx','osd','snap_layouts','snap_assist','tooltips','context_menus','explorer_tooltips','explorer_windows')
if($ExplorerAdmissionTest){if(!$Flyouts){throw 'ExplorerAdmissionTest requires Flyouts'};$common+="-DLG_RUNTIME_EXPLORER_ADMISSION_TEST=$([array]::IndexOf($explorerFamilies,$ExplorerAdmissionTest))"}
if($ExplorerFaultTest){if(!$Flyouts){throw 'ExplorerFaultTest requires Flyouts'};$faultBits=0;foreach($x in $ExplorerFaultTest){$i=[array]::IndexOf($explorerFamilies,$x);if($i -lt 0){throw "unknown family $x"};$faultBits=$faultBits -bor (1 -shl $i)};$common+="-DLG_RUNTIME_EXPLORER_FAULT_TEST=$faultBits"}
# S8 fix (test only): -SnapSettleTest MS makes Snap Assist's background capture item read 0x0 for the first MS of
# each showing, as a panel still laying out; a large MS never settles (one fault a showing, off at the limit).
if($SnapSettleTest -gt 0){if(!$Flyouts){throw 'SnapSettleTest requires Flyouts'};$common+="-DLG_RUNTIME_SNAP_SETTLE_TEST=$SnapSettleTest"}
# S8 fix (test only): -ChromeStripTest puts File Explorer's chrome glass 3 rows below the window's top, as on 23H2,
# so the glass strip over those rows shows on a build where the chrome starts at the top.
if($ChromeStripTest){if(!$Flyouts){throw 'ChromeStripTest requires Flyouts'};$common+='-DLG_RUNTIME_CHROME_STRIP_TEST'}
# -LitLog 1 (2026-12-23, by hand, never released): a note when two application buttons stay lit (taskbar_layout.hpp); 2: also
# buttons that ask for attention, to try the note out.
if($LitLog){if(!$Flyouts){throw 'LitLog requires Flyouts'};$common+="-DLG_RUNTIME_LIT_LOG=$LitLog"}
# Performance (test only, 2026-12-06): -TickCensus logs every 10 s where the taskbar thread's tick spends its cycles.
if($TickCensus){if(!$Flyouts){throw 'TickCensus requires Flyouts'};$common+='-DLG_RUNTIME_TICK_CENSUS'}
# -LoopProbe (with -TickCensus): every other census window the taskbar draws nothing, to count the capture frames that come without our presents.
if($LoopProbe){if(!$TickCensus){throw 'LoopProbe requires TickCensus'};$common+='-DLG_RUNTIME_LOOP_PROBE'}
# -NoQuiet (comparison builds only): the taskbar draws every new capture frame, as before 2026-12-06.
if($NoQuiet){$common+='-DLG_RUNTIME_NO_QUIET'}
if($SubscribeOnly){$common+='-DLG_RUNTIME_SUBSCRIBE_ONLY'}
if($SubscribeLookup){$common+='-DLG_RUNTIME_SUBSCRIBE_LOOKUP'}
# A VM test build that skips the Windows build and module pins (2026-12-03, lg_runtime::admission_probe).
if($AdmissionProbe){$common+='-DLG_ADMISSION_PROBE'}
# A VM test build (0.3.1, 2026-12-20): the module inventory answers unknown while Local\LiquidGlass.InventoryFault is set.
if($InventoryFaultTest){$common+='-DLG_RUNTIME_INVENTORY_FAULT'}
if($EarlyUnadvise){$common+='-DLG_RUNTIME_EARLY_UNADVISE'}
if($ReleaseDiagnostics){$common+='-DLG_RUNTIME_RELEASE_DIAGNOSTICS'}
if($ClassicGlass){$common+='-DLG_RUNTIME_CLASSIC_GLASS'}
if($TreeDump){$common+='-DLG_RUNTIME_TREE_DUMP'}
if($KeepDiagnostics){$common+='-DLG_RUNTIME_KEEP_DIAGNOSTICS'}
if($DualDisplay){$common+='-DLG_RUNTIME_DUAL_DISPLAY'}
if($AutoHide){$common+='-DLG_RUNTIME_AUTO_HIDE'}
if($HighRefresh){$common+='-DLG_RUNTIME_HIGH_REFRESH'}
if($CreditNative){$common+=@('-DLG_RUNTIME_CREDIT_NATIVE','-DLG_RUNTIME_CREDIT_SHADOW')}
if($CreditLive){$common+=@('-DLG_RUNTIME_CREDIT_LIVE','-DLG_RUNTIME_OWNED_TEST')}
if($HighRefresh -and $PendingFrame){$common+='-DLG_RUNTIME_PENDING_FRAME'}
$includes=@('-D_DEBUG','-DNOMINMAX',('-I'+(Join-Path $root 'include')),('-I'+(Join-Path $root 'mods/liquid-glass-taskbar/include')),('-I'+$shader.Include))
if($NoDebugLayer){$includes=@($includes|Where-Object {$_ -ne '-D_DEBUG'})}
$includes+=('-I'+$output)
if($Profile){$includes+='-DLG_RUNTIME_PROFILE'}
if($LatestCapture){$includes+='-DLG_RUNTIME_LATEST_CAPTURE'}
if($PendingFrame -and !$HighRefresh){$includes+='-DLG_RUNTIME_PENDING_FRAME'}
$sources=@('src/renderer/platform/windows/d3d11_backend.cpp','src/renderer/platform/windows/d3d11_graph.cpp','src/renderer/platform/windows/embedded_shaders.cpp','src/core/material.cpp','src/renderer/surface_field.cpp','mods/liquid-glass-taskbar/src/surface_model.cpp') | ForEach-Object {Join-Path $root $_}
if(!$CreditLive){
    & $Compiler @common @includes -shared (Join-Path $PSScriptRoot 'runtime_diagnostics.cpp') (Join-Path $PSScriptRoot 'exports.def') @sources -o (Join-Path $output 'taskbar_runtime.dll') -ld3d11 -ldxgi -ldcomp -ldwmapi -lcomctl32 -lkernel32 -lwindowsapp -lole32 -loleaut32 -luuid -luser32 -lgdi32 -lshell32 -lwtsapi32 @ownerLibs @inputLibs
    if($LASTEXITCODE -ne 0){throw 'Runtime TAP build failed'}
}
if($OwnedTest) {
    $ownedFlags=@();if($CreditShadow){$ownedFlags+='-DLG_RUNTIME_CREDIT_SHADOW'}
    & $Compiler @common @includes @ownedFlags -DLG_RUNTIME_OWNED_TEST -shared (Join-Path $PSScriptRoot 'runtime_diagnostics.cpp') (Join-Path $PSScriptRoot 'exports.def') @sources -o (Join-Path $output 'owned_runtime.dll') -ld3d11 -ldxgi -ldcomp -ldwmapi -lcomctl32 -lkernel32 -lwindowsapp -lole32 -loleaut32 -luuid -luser32 -lshell32 -lwtsapi32 @ownerLibs
    if($LASTEXITCODE -ne 0){throw 'Owned runtime TAP build failed'}
}
& $Compiler @common -municode (Join-Path $PSScriptRoot 'session_host.cpp') -o (Join-Path $output 'session_host.exe') -lole32 -luser32 -ladvapi32 -lbcrypt -lshell32
if($LASTEXITCODE -ne 0){throw 'Session host build failed'}
@{admission_probe=[bool]$AdmissionProbe;inventory_fault_test=[bool]$InventoryFaultTest;local_detectors=[bool]$useLocalDetectors;input_hook=[bool]$Flyouts;input_admission_test=[bool]$InputAdmissionTest;explorer_admission_test=$ExplorerAdmissionTest;explorer_fault_test=($ExplorerFaultTest -join ',');snap_settle_test=$SnapSettleTest;chrome_strip_test=[bool]$ChromeStripTest;tick_census=[bool]$TickCensus;loop_probe=[bool]$LoopProbe;quiet=(![bool]$NoQuiet);release_after_bind=(!$KeepDiagnostics -and !$SubscribeOnly -and !$EarlyUnadvise);tree_dump=[bool]$TreeDump;glass_model=$(if($ClassicGlass){'classic'}else{'optical-site-b'});release_diagnostics=[bool]$ReleaseDiagnostics;early_unadvise=[bool]$EarlyUnadvise;subscribe_only=[bool]$SubscribeOnly;subscribe_lookup=[bool]$SubscribeLookup;capture_visible=[bool]$CaptureVisible;remote_review=[bool]$RemoteReview;locator=[bool]($Locator -or $Flyouts);flyouts=[bool]$Flyouts;drawing_ablation=[bool]$DrawingAblation;freeze_drawing=[bool]$FreezeDrawing;static_source_ablation=[bool]$StaticSourceAblation;debug_layer_requested=(!$NoDebugLayer);credit_native=[bool]$CreditNative;credit_profile_schema=$(if($CreditNative){1}else{0});credit_live=[bool]$CreditLive;owned_only=[bool]$CreditLive;credit_shadow_schema=$(if($CreditShadow){1}else{0});profile=[bool]$Profile;latest_capture=[bool]$LatestCapture;pending_frame=[bool]$PendingFrame;dual_display=[bool]$DualDisplay;auto_hide=[bool]$AutoHide;high_refresh=[bool]$HighRefresh;rendering_event=$true;channel_version=$(if($CreditNative){9}elseif($CreditLive){8}elseif($HighRefresh -and $PendingFrame){7}elseif($HighRefresh){6}else{16});dispatch_interval_ms=4;warmup_frames_per_generation=60;pacing_replay_schema=$(if($OwnedTest -and $Profile){2}else{0})} | ConvertTo-Json | Set-Content (Join-Path $output 'build.json')
if($AdmissionProbe){Set-Content -LiteralPath (Join-Path $output 'admission-probe.txt') 'A VM test build: the Windows build and module pins are skipped. Never installed.'}
if($LitLog){Set-Content -LiteralPath (Join-Path $output 'lit-log.txt') "Notes when two application buttons stay lit (-LitLog $LitLog). Never released."}
if($InventoryFaultTest){Set-Content -LiteralPath (Join-Path $output 'inventory-fault-test.txt') 'A VM test build: the module inventory can be made unreadable on demand. Never installed.'}
if($useLocalDetectors){Write-Output 'local streaming detectors: built in (streaming_detectors.local.hpp)'}elseif($localDetectors){Write-Output 'local streaming detectors: left out (-NoLocalDetectors)'}
Write-Output "BUILD PASS: $output"
