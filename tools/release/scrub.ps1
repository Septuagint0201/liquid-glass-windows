# The scrub (docs/release-review-2026-12-04.md, L1): what must not be published, searched for in a folder about to
# be released. Dot-sourced by export.ps1 (the public source) and build.ps1 (the release zip).
#
# Searched for:
#   - user profile paths (a drive, then Users and a name) other than Public, and paths on drives other than C:;
#   - private network addresses (192.168.x.x, 172.16-31.x.x);
#   - e-mail addresses;
# the development PC's tool folder;
# every line of tools/release/scrub.local.txt (git-ignored): private names, account IDs, machine names and
#     anything else private, one literal per line ("re:" before a line makes it a regular expression).
# Text files are read line by line; executables and DLLs by their printable strings (ASCII and UTF-16), where
# build paths would show. A text finding that is fine can be allowed by its exact "path:line" in
# tools/release/scrub-allow.txt, with a reason after it.

function Get-LgScrubRules {
    $rules = [Collections.Generic.List[object]]::new()
    $rules.Add(@{ name = 'user profile path'; re = '(?i)\b[A-Z]:[\\/]+Users[\\/]+(?!Public\b)[^\\/\s"''`<>|]+' })
    $rules.Add(@{ name = 'path on a drive other than C:'; re = '(?i)(?<![A-Za-z0-9])[D-Z]:[\\/][^\s]' })
    $rules.Add(@{ name = 'private address'; re = '\b(?:192\.168|172\.(?:1[6-9]|2\d|3[01]))\.\d{1,3}\.\d{1,3}\b' })
    $rules.Add(@{ name = 'e-mail address'; re = '(?i)\b[A-Z0-9._%+-]+@[A-Z0-9.-]+\.[A-Z]{2,}\b' })
    $rules.Add(@{ name = "this PC's tool folder"; re = '(?i)Program' + ' Files 2' })
    $local = Join-Path $PSScriptRoot 'scrub.local.txt'
    if (Test-Path -LiteralPath $local) {
        foreach ($l in Get-Content -LiteralPath $local) {
            $t = $l.Trim(); if (-not $t -or $t.StartsWith('#')) { continue }
            if ($t.StartsWith('re:')) { $rules.Add(@{ name = 'local rule'; re = $t.Substring(3) }) }
            else { $rules.Add(@{ name = 'local rule'; re = '(?i)' + [regex]::Escape($t) }) }
        }
    } else { Write-Warning "no ${local}: only the built-in rules ran (no private names or accounts were searched for)" }
    , $rules
}

# Printable strings of a binary, ASCII and UTF-16LE, at least 6 characters long.
function Get-LgBinaryStrings([string]$Path) {
    $bytes = [IO.File]::ReadAllBytes($Path)
    $out = [Collections.Generic.List[string]]::new()
    $sb = [Text.StringBuilder]::new()
    foreach ($b in $bytes) { if ($b -ge 0x20 -and $b -lt 0x7F) { [void]$sb.Append([char]$b) } else { if ($sb.Length -ge 6) { $out.Add($sb.ToString()) }; [void]$sb.Clear() } }
    if ($sb.Length -ge 6) { $out.Add($sb.ToString()) }; [void]$sb.Clear()
    for ($i = 0; $i + 1 -lt $bytes.Length; $i += 2) {
        if ($bytes[$i + 1] -eq 0 -and $bytes[$i] -ge 0x20 -and $bytes[$i] -lt 0x7F) { [void]$sb.Append([char]$bytes[$i]) }
        else { if ($sb.Length -ge 6) { $out.Add($sb.ToString()) }; [void]$sb.Clear() }
    }
    if ($sb.Length -ge 6) { $out.Add($sb.ToString()) }
    , $out
}

# Every finding under $Root, as "relative/path:line: rule: text" (binaries: "relative/path: rule: string").
function Find-LgScrubFindings {
    param([Parameter(Mandatory)][string]$Root, [string[]]$Skip = @())
    $rules = Get-LgScrubRules
    $allowed = @{}
    $allowFile = Join-Path $PSScriptRoot 'scrub-allow.txt'
    if (Test-Path -LiteralPath $allowFile) { foreach ($l in Get-Content -LiteralPath $allowFile) { if ($l -match '^\s*([^#\s][^\s]*:\d+)\s') { $allowed[$Matches[1]] = $true } } }
    $text = '.md', '.txt', '.ps1', '.psm1', '.cpp', '.hpp', '.h', '.c', '.hlsl', '.cmake', '.json', '.def', '.manifest', '.py', '.yml', '.yaml', '.editorconfig', '.gitignore', '.gitattributes', ''
    $binary = '.dll', '.exe'
    $findings = [Collections.Generic.List[string]]::new()
    foreach ($f in Get-ChildItem -LiteralPath $Root -Recurse -File) {
        $rel = [IO.Path]::GetRelativePath($Root, $f.FullName).Replace('\', '/')
        if ($rel -in $Skip) { continue }
        $ext = $f.Extension.ToLowerInvariant()
        if ($ext -in $binary) {
            foreach ($s in (Get-LgBinaryStrings $f.FullName)) {
                foreach ($r in $rules) { if ([regex]::IsMatch($s, $r.re)) { $findings.Add("${rel}: $($r.name): $($s.Substring(0, [Math]::Min(160, $s.Length)))"); break } }
            }
            continue
        }
        if ($ext -notin $text) { continue }
        $n = 0
        foreach ($line in [IO.File]::ReadLines($f.FullName)) {
            ++$n
            foreach ($r in $rules) {
                if ([regex]::IsMatch($line, $r.re) -and -not $allowed.ContainsKey("${rel}:$n")) {
                    $t = $line.Trim(); $findings.Add("${rel}:${n}: $($r.name): $($t.Substring(0, [Math]::Min(160, $t.Length)))"); break
                }
            }
        }
    }
    , $findings
}
