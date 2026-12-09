#Requires -Version 7
<#
Reads one DWM module file (udwm.dll, dwmcore.dll or wuceffects.dll) offline with cdb and Microsoft's public symbols,
and works out the pin the DWM adapter needs for that exact build (2026-12-04):
  - the identity the adapter and the launcher check: time stamp, image size, checksum, SHA-256;
  - each hook's RVA, its first bytes and how many of them the hook may move (whole instructions, no RIP-relative
    operand, no branch, no jump from elsewhere in the function into them; 14..24 bytes);
  - each called function's RVA and first bytes;
  - the structure offsets, each from a named instruction pattern, cross-checked by a second function where one exists;
  - the route flags (where ExecuteBlur finds its visual, where the effect state is bound), read from the calls.
Anything that does not match exactly is refused with a reason, never guessed: a refused build gets no pin.

The module is only read. The symbols come from the cache in out/m6/symbols; with no -CacheOnly, a missing PDB is
fetched from Microsoft's symbol server (decision 2 of docs/m6-dwm-plan-2026-11-28.md).

  pwsh -File pin_tool.ps1 -Path <module file>[,...] [-OutDir <folder>] [-Cpp] [-CacheOnly]

Writes one JSON per module to -OutDir (default out/pins/read), prints a one-line verdict per module, and with -Cpp the
C++ initializers in the form of the adapter's pin headers. Exit code 1 if any module was refused.
#>
[CmdletBinding()]
param(
    [Parameter(Mandatory)][string[]]$Path,
    [string]$OutDir,
    [string]$SymbolCache,
    [switch]$CacheOnly,
    [switch]$Cpp,
    [switch]$PassThru,
    [string]$Cdb = 'C:\Program Files (x86)\Windows Kits\10\Debuggers\x64\cdb.exe'
)
Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$repo = (Resolve-Path (Join-Path $PSScriptRoot '..\..\..')).Path
if (-not $SymbolCache) { $SymbolCache = Join-Path $repo 'out\m6\symbols' }
if (-not $OutDir) { $OutDir = Join-Path $repo 'out\pins\read' }
$work = Join-Path $repo 'out\pins\work'
New-Item -ItemType Directory -Force -Path $OutDir, $work | Out-Null
if (-not (Test-Path -LiteralPath $Cdb)) { throw "cdb not found: $Cdb" }
$symPath = if ($CacheOnly) { "srv*$SymbolCache" } else { "srv*$SymbolCache*https://msdl.microsoft.com/download/symbols" }

$k_tool = 'pin_tool 1 (2026-12-04)'
$k_addr = '[0-9a-f]{8}`[0-9a-f]{8}'
$k_insn = "^(?<a>$k_addr) (?<hex>[0-9a-f]+)\s+(?<op>\S+)(?:\s+(?<ops>.*))?$"

# ---- the module's identity ----------------------------------------------------------------------------------------

function Read-PeIdentity([string]$file) {
    $b = [IO.File]::ReadAllBytes($file)
    if ($b.Length -lt 0x200 -or $b[0] -ne 0x4D -or $b[1] -ne 0x5A) { throw "not a PE file: $file" }
    $pe = [BitConverter]::ToInt32($b, 0x3C)
    if ([BitConverter]::ToUInt32($b, $pe) -ne 0x4550) { throw "not a PE file: $file" }
    $machine = [BitConverter]::ToUInt16($b, $pe + 4)
    $opt = $pe + 24
    if ($machine -ne 0x8664 -or [BitConverter]::ToUInt16($b, $opt) -ne 0x20B) { throw "not an x64 image: $file" }
    $vi = [Diagnostics.FileVersionInfo]::GetVersionInfo($file)
    [pscustomobject]@{
        time_stamp = [BitConverter]::ToUInt32($b, $pe + 8)
        image_base = [BitConverter]::ToUInt64($b, $opt + 24)
        image_size = [BitConverter]::ToUInt32($b, $opt + 56)
        checksum   = [BitConverter]::ToUInt32($b, $opt + 64)
        version    = '{0}.{1}.{2}.{3}' -f $vi.FileMajorPart, $vi.FileMinorPart, $vi.FileBuildPart, $vi.FilePrivatePart
        build      = $vi.FileBuildPart
        # "dwmcore", "udwm.dll", "wuceffects": the name without .dll on some builds
        original   = ("$($vi.OriginalFilename)".ToLowerInvariant() -replace '\.mui$', '' -replace '\.dll$', '') + '.dll'
        sha256     = (Get-FileHash -Algorithm SHA256 -LiteralPath $file).Hash
    }
}

# ---- cdb ----------------------------------------------------------------------------------------------------------

function ConvertFrom-CdbAddress([string]$s) { [Convert]::ToUInt64(($s -replace '`', ''), 16) }
function Format-Hex32([uint64]$v) { '0x{0:X8}' -f $v }

# Runs cdb -z on the module with the given steps ({tag, cmd}) and returns each step's output lines by tag.
function Invoke-CdbSteps([string]$file, [string]$module, [object[]]$steps) {
    $lines = [Collections.Generic.List[string]]::new()
    $lines.Add('.reload /f'); $lines.Add('.echo @@@ lm'); $lines.Add("lm m $module")
    foreach ($s in $steps) { $lines.Add(".echo @@@ $($s.tag)"); $lines.Add($s.cmd) }
    $lines.Add('.echo @@@ end'); $lines.Add('q')
    $cmdFile = Join-Path $work ("cdb-" + [guid]::NewGuid().ToString('n') + '.txt')
    Set-Content -LiteralPath $cmdFile -Value $lines -Encoding ascii
    try { $out = & $Cdb -z $file -y $symPath -cf $cmdFile 2>&1 }
    finally { Remove-Item -LiteralPath $cmdFile -ErrorAction SilentlyContinue }
    $sections = @{}; $cur = $null
    foreach ($o in $out) {
        $l = "$o"
        if ($l -match '^@@@ (.+)$') { $cur = $Matches[1]; $sections[$cur] = [Collections.Generic.List[string]]::new(); continue }
        if ($cur) { $sections[$cur].Add($l) }
    }
    $sections
}

# Instructions in a listing (u, uf, uf /o), with their RVAs.
function Get-Insns($lines, [uint64]$base) {
    if (-not $lines) { return @() }
    foreach ($l in $lines) {
        if ($l -notmatch $k_insn) { continue }
        $ops = "$($Matches['ops'])".Trim()
        [pscustomobject]@{
            rva  = [uint32]((ConvertFrom-CdbAddress $Matches.a) - $base)
            hex  = $Matches.hex
            len  = $Matches.hex.Length / 2
            op   = $Matches.op
            ops  = $ops
            text = "$($Matches.op) $ops".Trim()
        }
    }
}

function Get-XAddresses($lines, [uint64]$base) {
    if (-not $lines) { return @() }
    @($lines | Where-Object { $_ -match "^($k_addr) \w+!" } | ForEach-Object { [uint32]((ConvertFrom-CdbAddress $Matches[1]) - $base) } | Sort-Object -Unique)
}

# ---- what is read per module --------------------------------------------------------------------------------------

# kind: hook (the adapter patches it), call (the adapter calls it and checks its first bytes)
$k_recipes = @{
    'dwmcore.dll'    = @{
        module  = 'dwmcore'
        entries = [ordered]@{
            render_content        = @{ name = 'CVisual::RenderContent'; kind = 'hook' }
            add_batch_command     = @{ name = 'CDrawListBatchManager::AddBatchCommand'; kind = 'hook' }
            set_rendering_state   = @{ name = 'CD3DBatchExecutionContext::SetRenderingEffectState'; kind = 'hook' }
            set_state_on_device   = @{ name = 'CBrushRenderingEffect::SetStateOnDevice'; kind = 'hook' }
            pixel_shader_create   = @{ name = 'CD3DPixelShader::Create'; kind = 'hook' }
            effect_factory_create = @{ name = 'CBrushRenderingEffectFactory::CreateRenderingEffect'; kind = 'hook' }
            effect_delete         = @{ name = 'CBrushRenderingEffect::`scalar deleting destructor'''; kind = 'hook' }
            visual_get_hwnd       = @{ name = 'CVisual::GetHwnd'; kind = 'call' }
            fill_rects_solid      = @{ name = 'CDrawingContext::FillRectanglesWithSolidColor'; kind = 'call' }
            execute_blur          = @{ name = 'CRenderingTechnique::ExecuteBlur'; kind = 'hook' }
            current_visual        = @{ name = 'CDrawingContext::GetCurrentVisual'; kind = 'call' }
        }
        extra   = @(
            @{ tag = 'uf:InsertChild'; cmd = 'uf /o dwmcore!CVisual::InsertChild' }
            @{ tag = 'x:GetContentAsBrushNoRef'; cmd = 'x dwmcore!CVisual::GetContentAsBrushNoRef' }
            @{ tag = 'uf:GetContentAsBrushNoRef'; cmd = 'uf /o dwmcore!CVisual::GetContentAsBrushNoRef' }
            @{ tag = 'uf:GetContentBounds'; cmd = 'uf /o dwmcore!CVisual::GetContentBounds' }
            @{ tag = 'x:GetContentNoRef'; cmd = 'x dwmcore!CVisual::GetContentNoRef' }
            @{ tag = 'uf:GetContentNoRef'; cmd = 'uf /o dwmcore!CVisual::GetContentNoRef' }
            @{ tag = 'x:HasContent'; cmd = 'x dwmcore!CVisual::HasContent' }
            @{ tag = 'uf:HasContent'; cmd = 'uf /o dwmcore!CVisual::HasContent' }
            @{ tag = 'uf:ReleaseD3DResources'; cmd = 'uf /o dwmcore!CD3DPixelShader::ReleaseD3DResources' }
            @{ tag = 'x:CEffectBrush_vft'; cmd = 'x dwmcore!CEffectBrush::`vftable''' }
            @{ tag = 'x:CBrushRenderingEffect_vft'; cmd = 'x dwmcore!CBrushRenderingEffect::`vftable''' }
            @{ tag = 'calls:ExecuteBlur'; cmd = 'uf /c dwmcore!CRenderingTechnique::ExecuteBlur' }
            @{ tag = 'calls:EntryBatchRender'; cmd = 'uf /c dwmcore!CDrawListEntryBatch::Render' }
        )
    }
    'udwm.dll'       = @{
        module  = 'udwm'
        entries = [ordered]@{
            update_system_backdrop = @{ name = 'CTopLevelWindow::UpdateSystemBackdropVisual'; kind = 'hook' }
            backdrop_set_state     = @{ name = 'CSystemBackdropVisual::SetState'; kind = 'hook' }
        }
        extra   = @(
            @{ tag = 'uf:FindWindowDataByHwnd'; cmd = 'uf /o udwm!CWindowList::FindWindowDataByHwnd' }
            @{ tag = 'x:GetWindowData'; cmd = 'x udwm!CTopLevelWindow::GetWindowData' }
            @{ tag = 'uf:GetWindowData'; cmd = 'uf /o udwm!CTopLevelWindow::GetWindowData' }
        )
    }
    'wuceffects.dll' = @{
        module  = 'wuceffects'
        entries = [ordered]@{
            get_blur_params = @{ name = 'Windows::UI::Composition::EffectInstance::GetBlurParams'; kind = 'hook' }
        }
        extra   = @()
    }
}

# ---- entries ------------------------------------------------------------------------------------------------------

# An instruction the hook may move to its trampoline: no branch, call or return, and no operand that names an address
# (cdb prints RIP-relative and absolute operands with a 64-bit address, the only place a backtick appears).
function Test-Movable($i) {
    if ($i.op -match '^(j|call|ret|loop|int|syscall|sysenter|iret|ud2|hlt)') { return $false }
    if ($i.ops -match '`' -or $i.ops -match '\brip\b') { return $false }
    $true
}

function Read-Entry($S, [string]$key, $spec, [uint64]$base, [uint32]$rva, $why) {
    $ins = @(Get-Insns $S["u:$key"] $base)
    if (-not $ins -or $ins[0].rva -ne $rva) { $why.Add("$($spec.name): no listing at +0x$('{0:X}' -f $rva)"); return $null }
    # The listing must run on from the entry without a gap.
    $seq = [Collections.Generic.List[object]]::new(); $next = $rva
    foreach ($i in $ins) { if ($i.rva -ne $next) { break }; $seq.Add($i); $next += $i.len }

    if ($spec.kind -eq 'call') {
        # The bytes the adapter checks before it calls: whole instructions up to 12 bytes or the first return.
        $hex = ''; $n = 0; $all = ''; $m = 0; $done = $false
        foreach ($i in $seq) {
            if ($m + $i.len -gt 24) { break }
            $all += $i.hex; $m += $i.len
            if (-not $done) { $hex += $i.hex; $n += $i.len; $done = $i.op -like 'ret*' -or $n -ge 12 }
            if ($i.op -like 'ret*') { break }
        }
        if ($n -lt 8) { $why.Add("$($spec.name): only $n bytes to check"); return $null }
        return [pscustomobject]@{ name = $spec.name; kind = 'call'; rva = $rva; bytes = $hex.ToUpperInvariant(); check = $n; valid = @($n)
            full = $all.ToUpperInvariant(); notes = @() }
    }

    # A hook: where may the moved bytes end?
    $targets = @(Get-Insns $S["uf:$key"] $base | Where-Object { $_.op -match '^(j|loop)' -and $_.ops -match "\(($k_addr)\)$" } |
        ForEach-Object { $null = $_.ops -match "\(($k_addr)\)$"; [uint32]((ConvertFrom-CdbAddress $Matches[1]) - $base) })
    if (-not $S["uf:$key"] -or -not @(Get-Insns $S["uf:$key"] $base)) { $why.Add("$($spec.name): no whole-function listing"); return $null }
    $notes = @()
    if ($targets -contains $rva) { $notes += 'a branch in the function goes back to its entry' }
    $hex = ''; $n = 0; $valid = @()
    foreach ($i in $seq) {
        if (-not (Test-Movable $i)) { break }
        if ($n + $i.len -gt 24) { break }
        $hex += $i.hex; $n += $i.len
        if (@($targets | Where-Object { $_ -gt $rva -and $_ -lt $rva + $n }).Count) { break }
        if ($n -ge 14) { $valid += $n }
    }
    if (-not $valid) { $why.Add("$($spec.name): no 14..24-byte run of movable instructions at the entry"); return $null }
    $check = $valid[0]
    [pscustomobject]@{ name = $spec.name; kind = 'hook'; rva = $rva; bytes = $hex.Substring(0, $check * 2).ToUpperInvariant()
        check = $check; valid = $valid; full = $hex.ToUpperInvariant(); notes = $notes }
}

# ---- offsets ------------------------------------------------------------------------------------------------------

function Find-Values($insns, [string]$regex) {
    @($insns | Where-Object { $_.text -match $regex } | ForEach-Object { $null = $_.text -match $regex; [Convert]::ToUInt32($Matches.x, 16) })
}

# One offset from a primary pattern, agreed by every cross-check that finds anything. $cross: scriptblocks giving values.
function Resolve-Offset([string]$what, [uint32[]]$primary, [hashtable]$cross, $why, $notes) {
    $p = @($primary | Sort-Object -Unique)
    if ($p.Count -ne 1) { $why.Add("${what}: the pattern gave $($p.Count) values ($((@($p | ForEach-Object { '0x{0:X}' -f $_ })) -join ', '))"); return $null }
    $v = $p[0]; $agreed = 0
    foreach ($k in $cross.Keys) {
        $c = @($cross[$k] | Sort-Object -Unique)
        if (-not $c) { continue }
        if ($c.Count -ne 1 -or $c[0] -ne $v) { $why.Add("${what}: 0x$('{0:X}' -f $v), but $k gives $((@($c | ForEach-Object { '0x{0:X}' -f $_ })) -join ', ')"); return $null }
        $agreed++
    }
    if ($cross.Count -and -not $agreed) { $why.Add("${what}: 0x$('{0:X}' -f $v) with no cross-check found"); return $null }
    $notes.Add("${what} 0x$('{0:X}' -f $v) ($agreed cross-check$(if ($agreed -ne 1) { 's' }))")
    $v
}

# A register loaded from [reg+X] and used as a base within the next $within instructions in a way $use matches.
function Find-LoadThenUse($insns, [string]$load, [string]$use, [int]$within) {
    $list = @($insns)
    for ($i = 0; $i -lt $list.Count; ++$i) {
        if ($list[$i].text -notmatch $load) { continue }
        $r = $Matches.r; $x = [Convert]::ToUInt32($Matches.x, 16)
        for ($j = $i + 1; $j -le [Math]::Min($i + $within, $list.Count - 1); ++$j) {
            if ($list[$j].text -match ($use -replace '<r>', [regex]::Escape($r))) { $x; break }
            if ($list[$j].text -match "^\w+ $([regex]::Escape($r))\b") { break }   # the register written again
        }
    }
}

function Read-DwmcoreOffsets($S, [uint64]$base, $why, $notes) {
    $o = [ordered]@{}
    $insert = @(Get-Insns $S['uf:InsertChild'] $base)
    $o.visual_parent_offset = Resolve-Offset 'CVisual parent' (Find-Values $insert '^cmp qword ptr \[rdx\+(?<x>[0-9A-F]+)h\],rcx$') @{
        'InsertChild store' = @(Find-Values $insert '^mov qword ptr \[(?!rsp|rbp)\w+\+(?<x>[0-9A-F]+)h\],r\w+$' | Where-Object { $_ -in (Find-Values $insert '^cmp qword ptr \[rdx\+(?<x>[0-9A-F]+)h\],rcx$') })
    } $why $notes

    $renderHead = @(Get-Insns $S['u:render_content'] $base)
    $render = @(Get-Insns $S['uf:render_content'] $base)
    $content = @(Find-Values $renderHead '^cmp qword ptr \[\w+\+(?<x>[0-9A-F]+)h\],0$' | Select-Object -First 1)
    $cross = @{ 'RenderContent load' = @(Find-Values $render '^mov \w+,qword ptr \[(?!rsp|rbp)\w+\+(?<x>[0-9A-F]+)h\]$' | Where-Object { $_ -in $content }) }
    if (@(Get-XAddresses $S['x:GetContentAsBrushNoRef'] $base).Count -eq 1) {
        $cross['GetContentAsBrushNoRef'] = @(Find-Values (Get-Insns $S['uf:GetContentAsBrushNoRef'] $base) '^mov rcx,qword ptr \[rcx\+(?<x>[0-9A-F]+)h\]$')
    }
    # Accessors that exist in some builds (2026-12-04: they confirm 26100.5074's move of the content from +0xF8 to +0x100).
    if (@(Get-XAddresses $S['x:GetContentNoRef'] $base).Count -eq 1) {
        $cross['GetContentNoRef'] = @(Find-Values (Get-Insns $S['uf:GetContentNoRef'] $base) '^mov rax,qword ptr \[rcx\+(?<x>[0-9A-F]+)h\]$')
    }
    if (@(Get-XAddresses $S['x:HasContent'] $base).Count -eq 1) {
        $cross['HasContent'] = @(Find-Values (Get-Insns $S['uf:HasContent'] $base) '^cmp qword ptr \[rcx\+(?<x>[0-9A-F]+)h\],0$')
    }
    $o.visual_content_offset = Resolve-Offset 'CVisual content' $content $cross $why $notes

    $bounds = @(Get-Insns $S['uf:GetContentBounds'] $base)
    $size = @(Find-Values $bounds '^lea rdx,\[(?!rsp|rbp)\w+\+(?<x>[0-9A-F]+)h\]$')
    # RenderContent reads the width and height as floats: through a lea (26100 from 3912, 22621), or directly as a
    # pair at X and X+4 from one base (26100 before 3912).
    $pairs = @(foreach ($i in $render) {
            if ($i.text -notmatch '^movss xmm\d+,dword ptr \[(?<b>(?!rsp|rbp)\w+)\+(?<x>[0-9A-F]+)h\]$') { continue }
            $b = $Matches.b; $x = [Convert]::ToUInt32($Matches.x, 16)
            if ($x -in $size -and @($render | Where-Object { $_.text -match ('^movss xmm\d+,dword ptr \[' + $b + '\+0?' + ('{0:X}' -f ($x + 4)) + 'h\]$') }).Count) { $x }
        })
    $o.visual_size_offset = Resolve-Offset 'CVisual size' $size @{
        'RenderContent float read' = @(Find-LoadThenUse $render '^lea (?<r>\w+),\[(?!rsp|rbp)\w+\+(?<x>[0-9A-F]+)h\]$' '^movss xmm\d+,dword ptr \[<r>\]$' 8)
        'RenderContent float pair' = $pairs
    } $why $notes

    $sres = @(Get-Insns $S['uf:set_rendering_state'] $base)
    if (-not @($sres | Select-Object -First 16 | Where-Object { $_.text -eq 'mov rbx,rcx' })) { $why.Add('SetRenderingEffectState: this is not kept in rbx') }
    else {
        $dc = @(Find-LoadThenUse $sres '^mov (?<r>rcx),qword ptr \[rbx\+(?<x>[0-9A-F]+)h\]$' '^mov \w+,qword ptr \[<r>\]$' 6)
        $o.batch_context_device_context_offset = Resolve-Offset 'batch context device context' $dc @{} $why $notes
    }

    $release = @(Get-Insns $S['uf:ReleaseD3DResources'] $base)
    $ps = @(Find-Values $release '^mov rcx,qword ptr \[rcx\+(?<x>[0-9A-F]+)h\]$' | Select-Object -First 1)
    $o.pixel_shader_object_offset = Resolve-Offset 'CD3DPixelShader shader' $ps @{
        'ReleaseD3DResources clear' = @(Find-Values $release '^and qword ptr \[\w+\+(?<x>[0-9A-F]+)h\],0$')
    } $why $notes

    $vts = @(Get-XAddresses $S['x:CEffectBrush_vft'] $base)
    if ($vts.Count -lt 1 -or $vts.Count -gt 4) { $why.Add("CEffectBrush: $($vts.Count) vftables (the pin holds 1..4)") }
    $o.effect_brush_vtables = $vts
    $bre = @(Get-XAddresses $S['x:CBrushRenderingEffect_vft'] $base)
    if ($bre.Count -ne 1) { $why.Add("CBrushRenderingEffect: $($bre.Count) vftables") } else { $o.brush_rendering_effect_vt = $bre[0] }

    $blurCalls = "$($S['calls:ExecuteBlur'] -join "`n")"
    $o.current_visual_direct = $blurCalls -match 'call to dwmcore!CDrawingContext::GetCurrentVisual '
    if (-not $blurCalls -or $blurCalls -notmatch 'call to dwmcore!') { $why.Add('ExecuteBlur: no call listing') }
    $renderCalls = "$($S['calls:EntryBatchRender'] -join "`n")"
    if ($renderCalls -match 'call to dwmcore!CBrushRenderingEffect::SetStateOnDevice ') { $o.set_state_on_effect = $true }
    elseif ($renderCalls -match 'call to dwmcore!CD3DBatchExecutionContext::SetRenderingEffectState ') { $o.set_state_on_effect = $false }
    else { $why.Add('CDrawListEntryBatch::Render calls neither SetStateOnDevice nor SetRenderingEffectState') }
    $o
}

function Read-UdwmOffsets($S, [uint64]$base, $why, $notes) {
    $o = [ordered]@{}
    $update = @(Get-Insns $S['uf:update_system_backdrop'] $base)
    $load = '^mov (?<r>\w+),qword ptr \[(?!rsp|rbp)\w+\+(?<x>[0-9A-F]+)h\]$'
    if (@(Get-XAddresses $S['x:GetWindowData'] $base).Count -eq 1) {
        # 26100: the accessor, confirmed by UpdateSystemBackdropVisual loading the same field and reading bytes through
        # it (the window data's own fields move: its activation byte is +0x2A0 before 26100.7019, +0x2E0 from then).
        $acc = @(Find-Values (Get-Insns $S['uf:GetWindowData'] $base) '^mov rax,qword ptr \[rcx\+(?<x>[0-9A-F]+)h\]$')
        $o.window_data_offset = Resolve-Offset 'CTopLevelWindow window data' $acc @{
            'UpdateSystemBackdropVisual byte read' = @(Find-LoadThenUse $update $load 'byte ptr \[<r>\+0?[0-9A-F]+h\]' 6 | Where-Object { $_ -in $acc })
        } $why $notes
    } else {
        # 22621 (no accessor): the field UpdateSystemBackdropVisual loads and reads the activation byte (+0x2A0) through.
        $o.window_data_offset = Resolve-Offset 'CTopLevelWindow window data' @(Find-LoadThenUse $update $load '\[<r>\+2A0h\]' 6) @{} $why $notes
    }
    $find = @(Get-Insns $S['uf:FindWindowDataByHwnd'] $base)
    $o.window_data_hwnd_offset = Resolve-Offset 'CWindowData HWND' (Find-Values $find '^cmp qword ptr \[(?!rsp|rbp)\w+\+(?<x>[0-9A-F]+)h\],(?!rsp)r\w+$') @{} $why $notes
    $o
}

# ---- one module ---------------------------------------------------------------------------------------------------

function Read-Module([string]$file) {
    $file = (Resolve-Path -LiteralPath $file).Path
    $id = Read-PeIdentity $file
    $name = $id.original
    if (-not $k_recipes.ContainsKey($name)) { throw "${file}: $name is not a module the adapter pins" }
    if ((Split-Path -Leaf $file).ToLowerInvariant() -ne $name) {
        # cdb names the module after the file: read a copy under the module's own name
        $dir = Join-Path $work ([guid]::NewGuid().ToString('n')); New-Item -ItemType Directory -Path $dir | Out-Null
        Copy-Item -LiteralPath $file -Destination (Join-Path $dir $name); $readFile = Join-Path $dir $name
    } else { $readFile = $file; $dir = $null }
    $r = $k_recipes[$name]
    $why = [Collections.Generic.List[string]]::new(); $notes = [Collections.Generic.List[string]]::new()
    $family = switch ($id.build) { 22621 { '22621' } 26100 { '26100' } default { $null } }
    if (-not $family) { $why.Add("build $($id.build): no codegen family known (22621 or 26100)") }

    # Pass 1: the entries' addresses. Pass 2: every listing by the exact address (cdb's u and uf do not take every
    # decorated name, such as `scalar deleting destructor').
    $addr = @{}
    try {
        $steps = [Collections.Generic.List[object]]::new()
        foreach ($k in $r.entries.Keys) { $steps.Add(@{ tag = "x:$k"; cmd = "x $($r.module)!$($r.entries[$k].name)" }) }
        $X = Invoke-CdbSteps $readFile $r.module $steps
        $steps = [Collections.Generic.List[object]]::new()
        foreach ($k in $r.entries.Keys) {
            $a = @(Get-XAddresses $X["x:$k"] $id.image_base)
            if ($a.Count -ne 1) { $why.Add("$($r.entries[$k].name): $($a.Count) addresses"); continue }
            $addr[$k] = $a[0]; $abs = '0x{0:X}' -f ($id.image_base + $a[0])
            $steps.Add(@{ tag = "u:$k"; cmd = "u $abs L24" })
            if ($r.entries[$k].kind -eq 'hook') { $steps.Add(@{ tag = "uf:$k"; cmd = "uf /o $abs" }) }
        }
        foreach ($s in $r.extra) { $steps.Add($s) }
        $S = Invoke-CdbSteps $readFile $r.module $steps
        $S['lm'] = $X['lm']
    }
    finally { if ($dir) { Remove-Item -LiteralPath $dir -Recurse -Force -ErrorAction SilentlyContinue } }

    $pdb = $null
    $lm = "$($S['lm'] -join "`n")"
    if ($lm -match '\((private )?pdb symbols\)\s+(?<p>\S.*)') { $pdb = $Matches.p.Trim() } else { $why.Add('no matching PDB (lm shows no pdb symbols)') }

    $entries = [ordered]@{}; $sideWhy = @{}
    if ($pdb) {
        foreach ($k in $r.entries.Keys) {
            if (-not $addr.ContainsKey($k)) { continue }
            # Of the two effect state functions, only the one the route uses must qualify (picked below).
            $w = if ($k -in 'set_rendering_state', 'set_state_on_device') { [Collections.Generic.List[string]]::new() } else { $why }
            $e = Read-Entry $S $k $r.entries[$k] $id.image_base $addr[$k] $w
            if ($e) { $entries[$k] = $e } elseif ($w -ne $why) { $sideWhy[$k] = @($w) }
        }
    }
    $offsets = [ordered]@{}
    if ($pdb -and $name -eq 'dwmcore.dll') { $offsets = Read-DwmcoreOffsets $S $id.image_base $why $notes }
    if ($pdb -and $name -eq 'udwm.dll') { $offsets = Read-UdwmOffsets $S $id.image_base $why $notes }
    # dwmcore: the effect state hook is the one the main draw path reaches
    if ($name -eq 'dwmcore.dll' -and $offsets.Contains('set_state_on_effect')) {
        $pick = if ($offsets.set_state_on_effect) { 'set_state_on_device' } else { 'set_rendering_state' }
        if ($entries.Contains($pick)) { $entries['set_effect_state'] = $entries[$pick] }
        else { $why.Add("the effect state hook ($pick) was not read$(if ($sideWhy[$pick]) { ': ' + ($sideWhy[$pick] -join '; ') })") }
    }
    foreach ($e in $entries.Values) { foreach ($n in $e.notes) { $why.Add("$($e.name): $n") } }

    [pscustomobject]@{
        tool       = $k_tool
        read_at    = (Get-Date).ToString('s')
        file       = $file
        module     = $name
        version    = $id.version
        family     = $family
        time_stamp = Format-Hex32 $id.time_stamp
        image_size = Format-Hex32 $id.image_size
        checksum   = Format-Hex32 $id.checksum
        sha256     = $id.sha256
        pdb        = $pdb
        entries    = $entries
        offsets    = $offsets
        notes      = @($notes)
        refused    = @($why)
    }
}

# ---- C++ in the form of the pin headers ---------------------------------------------------------------------------

function Format-Bytes([string]$hex) { (@(for ($i = 0; $i -lt $hex.Length; $i += 2) { '0x' + $hex.Substring($i, 2) }) -join ',') }
function Format-Entry($e) { '{{0x{0:X8}u, {{{1}}}, {2}}}' -f $e.rva, (Format-Bytes $e.bytes), $e.check }

function Format-Cpp($p) {
    $t = [Convert]::ToUInt32($p.time_stamp, 16)
    $lines = [Collections.Generic.List[string]]::new()
    $lines.Add("// pins.hpp ($($p.module) $($p.version), $k_tool)")
    $lines.Add(('    {{L"{0}", L"{1}", {2}u, {3}u, {4}u,' -f $p.module, $p.version, $p.time_stamp.Replace('0x', '0x'), $p.image_size, $p.checksum))
    $lines.Add("     `"$($p.sha256)`"},")
    $o = $p.offsets; $e = $p.entries
    switch ($p.module) {
        'dwmcore.dll' {
            $vts = @($o.effect_brush_vtables) + @(0, 0, 0, 0) | Select-Object -First 4
            $lines.Add("// dwmcore_pins.hpp")
            $lines.Add("    {   // $($p.version)")
            $lines.Add(('        0x{0:X8}u,' -f $t))
            foreach ($k in 'render_content', 'add_batch_command', 'set_effect_state', 'pixel_shader_create', 'effect_factory_create',
                'effect_delete', 'visual_get_hwnd', 'fill_rects_solid', 'execute_blur', 'current_visual') { $lines.Add("        $(Format-Entry $e[$k]),") }
            foreach ($k in 'visual_parent_offset', 'visual_content_offset', 'visual_size_offset', 'batch_context_device_context_offset', 'pixel_shader_object_offset') {
                $lines.Add(('        0x{0:X},' -f $o[$k]))
            }
            $lines.Add('        {' + ((@($vts | ForEach-Object { if ($_) { '0x{0:X8}u' -f $_ } else { '0u' } })) -join ', ') + '},')
            $lines.Add(('        0x{0:X8}u,' -f $o.brush_rendering_effect_vt))
            $lines.Add("        $("$($o.current_visual_direct)".ToLowerInvariant()),")
            $lines.Add("        $("$($o.set_state_on_effect)".ToLowerInvariant()),")
            $lines.Add('    },')
        }
        'udwm.dll' {
            $lines.Add("// udwm_pins.hpp")
            $lines.Add(('    {{0x{0:X8}u, {1}, {2}, 0x{3:X}, 0x{4:X}}},   // {5}' -f $t, (Format-Entry $e.update_system_backdrop), (Format-Entry $e.backdrop_set_state),
                    $o.window_data_offset, $o.window_data_hwnd_offset, $p.version))
        }
        'wuceffects.dll' {
            $lines.Add("// wuceffects_pins.hpp")
            $lines.Add(('    {{0x{0:X8}u, {1}u, {2}u,   // {3}' -f $t, $p.image_size, $p.checksum, $p.version))
            $lines.Add("     $(Format-Entry $e.get_blur_params)},")
        }
    }
    $lines
}

# ---- main ---------------------------------------------------------------------------------------------------------

$refused = 0
foreach ($f in @($Path | ForEach-Object { $_ -split ',' } | Where-Object { $_ })) {   # pwsh -File passes a list as one string
    $p = Read-Module $f
    $stem = '{0}-{1}-{2}' -f ($p.module -replace '\.dll$', ''), $p.version, $p.time_stamp.Substring(2)
    $p | ConvertTo-Json -Depth 6 | Set-Content -LiteralPath (Join-Path $OutDir "$stem.json") -Encoding utf8
    if ($p.refused.Count) { ++$refused; "REFUSED $($p.module) $($p.version) ($($p.time_stamp)): $($p.refused -join '; ')" }
    else { "ok      $($p.module) $($p.version) ($($p.time_stamp)): $($p.entries.Count) entries, $(@($p.offsets.Keys).Count) offsets and flags" }
    if ($Cpp -and -not $p.refused.Count) { Format-Cpp $p }
    if ($PassThru) { $p }
}
if ($refused) { exit 1 }
