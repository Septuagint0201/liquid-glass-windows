# The tray panel (0.2.1-preview.1, docs/tray-panel-plan-2026-12-10.md): builds lg_panel.exe into out/verify/panel/<stamp>
# with build.json. The manifest (maxversiontested 1903, per-monitor DPI v2, common controls 6) is embedded through a .res
# file written here, which lld links as it is (no resource compiler ships with the toolchain; S2). The panel reads the
# taskbar runtime's control channel, so it is built from the same source as the runtime it ships with.
[CmdletBinding()]
param([string]$Compiler,
      # The DWM adapter's test switch for the panel (2026-12-13): udwm.dll on disk taken as having no pin, so the panel says
      # why the DWM part stays out on a PC whose files are pinned. Such a build is never shipped: pin-test.txt in it says so.
      [switch]$PinTest)
$ErrorActionPreference='Stop'
$root=(Resolve-Path (Join-Path $PSScriptRoot '../..')).Path
. (Join-Path $root 'tools/toolchain.ps1')
$Compiler=Resolve-LiquidGlassClang $Compiler
$output=Join-Path $root ('out/verify/panel/'+[DateTime]::UtcNow.ToString('yyyyMMdd-HHmmss-fff')+$(if($PinTest){'-pintest'}))
New-Item -ItemType Directory -Force $output | Out-Null
$pinDefine=@(); if($PinTest){ $pinDefine=@('-DLG_PIN_TEST=1'); Set-Content (Join-Path $output 'pin-test.txt') 'udwm.dll taken as having no pin: a test build, never to be shipped' }

# A Win32 .res file: the empty first entry, then RT_MANIFEST (24), ID 1 (the process's manifest), en-US.
# The manifest goes in with LF line endings whatever the checkout gave it (2026-12-20): a git archive wrote CRLF where
# this PC's working tree had LF, so two builds of one commit embedded different bytes.
function Write-ManifestRes([string]$manifest,[string]$path) {
    $data=[Text.Encoding]::UTF8.GetBytes(([IO.File]::ReadAllText($manifest,[Text.UTF8Encoding]::new($false)) -replace "`r`n","`n"))
    $stream=[IO.MemoryStream]::new(); $w=[IO.BinaryWriter]::new($stream)
    function Entry([uint32]$size,[uint16]$type,[uint16]$name,[uint16]$flags,[uint16]$language) {
        $w.Write([uint32]$size); $w.Write([uint32]0x20)
        $w.Write([uint16]0xFFFF); $w.Write($type); $w.Write([uint16]0xFFFF); $w.Write($name)
        $w.Write([uint32]0); $w.Write($flags); $w.Write($language); $w.Write([uint32]0); $w.Write([uint32]0)
    }
    Entry 0 0 0 0 0
    Entry ([uint32]$data.Length) 24 1 0x1030 0x0409
    $w.Write($data); while($stream.Length % 4){ $w.Write([byte]0) }
    $w.Flush(); [IO.File]::WriteAllBytes($path,$stream.ToArray())
}
$res=Join-Path ([IO.Path]::GetTempPath()) ('lg-panel-'+[guid]::NewGuid().ToString('N')+'.res')
Write-ManifestRes (Join-Path $PSScriptRoot 'panel/app.manifest') $res
try {
    $common=@('--target=x86_64-w64-windows-gnu','-std=c++23','-O2','-Wall','-Wextra','-Werror','-static','-DNOMINMAX','-DUNICODE','-D_UNICODE','-D_WIN32_WINNT=0x0A00','-DWINVER=0x0A00')+(Get-LiquidGlassPathMapFlags -Root $root -Compiler $Compiler)+(Get-LiquidGlassReproducibleLinkFlags)
    # The DWM adapter's folder for its pin table (2026-12-13): the panel says when Windows' DWM files have no pin.
    $includes=@(('-I'+(Join-Path $root 'include')),('-I'+(Join-Path $root 'mods/liquid-glass-taskbar/include')),('-I'+(Join-Path $root 'mods/liquid-glass-taskbar/runtime')),('-I'+(Join-Path $root 'mods/liquid-glass-dwm/adapter')))
    & $Compiler @common @pinDefine @includes -municode -mwindows (Join-Path $PSScriptRoot 'panel/panel.cpp') $res -o (Join-Path $output 'lg_panel.exe') -lwindowsapp -lole32 -loleaut32 -luuid -luser32 -lgdi32 -lshell32 -ladvapi32 -ldwmapi -lpsapi -lbcrypt -lversion
    if($LASTEXITCODE -ne 0){ throw 'Panel build failed' }
} finally { Remove-Item -LiteralPath $res -ErrorAction SilentlyContinue }
[ordered]@{component='panel';panel_sha256=(Get-FileHash (Join-Path $output 'lg_panel.exe')).Hash} | ConvertTo-Json | Set-Content (Join-Path $output 'build.json')
Write-Output "BUILD PASS: $output"
