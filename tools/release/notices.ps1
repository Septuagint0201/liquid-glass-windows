#Requires -Version 7
<#
THIRD-PARTY-NOTICES.txt at the repository's root (2026-12-20). Every release binary is linked with -static against the
compiler's own runtimes, so each one carries parts of:
  - LLVM's libc++, libc++abi, libunwind and compiler-rt builtins (Apache License 2.0 with LLVM Exceptions);
  - the MinGW-w64 runtime, whose COPYING.MinGW-w64-runtime.txt lists notices that must ship with binaries;
  - C++/WinRT's headers (MIT), in the binaries that use Windows Runtime types.
The licence texts come from the compiler's own folder, so the file matches the compiler a release is built with.
  notices.ps1           writes the file for the compiler in use (Resolve-LiquidGlassClang).
  notices.ps1 -Check    compares instead: the release build (build.ps1) refuses a package whose notices are not those
                        of the compiler it was built with (run this script and commit the file).
0.2.0-preview.1 to 0.2.7-preview.1 shipped the same runtimes without these notices.
#>
[CmdletBinding()]
param([string]$Compiler, [switch]$Check)
Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
$repo = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
. (Join-Path $repo 'tools\toolchain.ps1')
$info = Get-LiquidGlassToolchainInfo -Compiler (Resolve-LiquidGlassClang $Compiler)
foreach ($k in 'clang', 'mingw_w64', 'cppwinrt') { if (-not $info[$k]) { throw "the compiler's $k version was not found under its folder" } }
foreach ($f in $info.llvm_license, $info.mingw_notices) { if (-not (Test-Path -LiteralPath $f -PathType Leaf)) { throw "not found: $f" } }
function Read-Text([string]$path) { ([IO.File]::ReadAllText($path) -replace "`r`n", "`n").TrimEnd("`n") }
$rule = '=' * 78
$mit = @'
MIT License

Copyright (c) Microsoft Corporation.

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
'@ -replace "`r`n", "`n"
$text = @"
Third-party notices for Liquid Glass
$rule

Liquid Glass is under the MIT License (LICENSE). Its release binaries (the .exe and .dll files in the release zip)
are built with clang $($info.clang) for $($info.target) and linked statically against the runtime libraries that come
with that compiler. The parts they contain, with their licences and the notices those licences require:

1. LLVM runtime libraries: libc++, libc++abi, libunwind and the compiler-rt builtins (LLVM $($info.clang)).
   Apache License v2.0 with LLVM Exceptions. https://llvm.org
2. MinGW-w64 runtime (mingw-w64 $($info.mingw_w64)). https://www.mingw-w64.org
3. C++/WinRT $($info.cppwinrt), headers compiled into the binaries that use Windows Runtime types
   (taskbar_runtime.dll, shell_glass_tap.dll, shell_glass_host.exe, lg_panel.exe).
   MIT License, Copyright (c) Microsoft Corporation. https://github.com/microsoft/cppwinrt

$rule
1. LLVM runtime libraries
$rule

$(Read-Text $info.llvm_license)

$rule
2. MinGW-w64 runtime
$rule

$(Read-Text $info.mingw_notices)

$rule
3. C++/WinRT
$rule

$($mit.TrimEnd("`n"))
"@ -replace "`r`n", "`n"
$text = $text.TrimEnd("`n") + "`n"
$path = Join-Path $repo 'THIRD-PARTY-NOTICES.txt'
if ($Check) {
    $have = if (Test-Path -LiteralPath $path) { [IO.File]::ReadAllText($path) -replace "`r`n", "`n" } else { '' }
    if ($have -ne $text) { Write-Output "FAIL: THIRD-PARTY-NOTICES.txt is not the one for clang $($info.clang) (mingw-w64 $($info.mingw_w64), C++/WinRT $($info.cppwinrt)): run tools\release\notices.ps1 and commit it"; exit 1 }
    "PASS: THIRD-PARTY-NOTICES.txt matches clang $($info.clang), mingw-w64 $($info.mingw_w64), C++/WinRT $($info.cppwinrt)"
    return
}
[IO.File]::WriteAllText($path, $text, [Text.UTF8Encoding]::new($false))
"wrote $path for clang $($info.clang), mingw-w64 $($info.mingw_w64), C++/WinRT $($info.cppwinrt)"
