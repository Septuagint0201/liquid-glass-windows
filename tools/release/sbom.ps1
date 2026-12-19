#Requires -Version 7
<#
The release's SBOM (2026-12-20): an SPDX 2.3 JSON document beside the zip, written by the release build (build.ps1).
It describes the zip as one package, every file in it (path, SHA-1 and SHA-256, licence), and the three third-party
parts the binaries link statically (THIRD-PARTY-NOTICES.txt): the LLVM runtime libraries, the MinGW-w64 runtime and,
in four of them, C++/WinRT's headers.
  sbom.ps1 -Package <package folder> -Zip <zip> -Version <v> -Commit <sha> -Out <file.spdx.json> [-Compiler <clang>]
#>
[CmdletBinding()]
param([Parameter(Mandatory)][string]$Package, [Parameter(Mandatory)][string]$Zip, [Parameter(Mandatory)][string]$Version,
      [Parameter(Mandatory)][string]$Commit, [Parameter(Mandatory)][string]$Out, [string]$Compiler)
Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
$repo = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
. (Join-Path $repo 'tools\toolchain.ps1')
$info = Get-LiquidGlassToolchainInfo -Compiler (Resolve-LiquidGlassClang $Compiler)
$site = 'https://github.com/Septuagint0201/liquid-glass-windows'
$zipName = Split-Path -Leaf $Zip
$own = 'SPDXRef-Package-liquid-glass'
$llvm = 'SPDXRef-Package-llvm-runtimes'; $mingw = 'SPDXRef-Package-mingw-w64-runtime'; $winrt = 'SPDXRef-Package-cppwinrt'
# The binaries built with C++/WinRT's headers. Checked below against the binaries themselves (its WINRT_ error strings).
$withWinrt = @('taskbar_runtime.dll', 'shell_glass_tap.dll', 'shell_glass_host.exe', 'lg_panel.exe')
$binaryLicence = 'MIT AND Apache-2.0 WITH LLVM-exception AND LicenseRef-MinGW-w64-runtime'

$files = @(); $relationships = @([ordered]@{ spdxElementId = 'SPDXRef-DOCUMENT'; relationshipType = 'DESCRIBES'; relatedSpdxElement = $own })
$i = 0
foreach ($f in Get-ChildItem -LiteralPath $Package -Recurse -File | Sort-Object FullName) {
    $i++; $id = "SPDXRef-File-$i"
    $rel = [IO.Path]::GetRelativePath($Package, $f.FullName).Replace('\', '/')
    $binary = $f.Extension -in '.exe', '.dll'
    # MIT covers both Liquid Glass's own code and C++/WinRT's headers.
    $licence = if ($binary) { $binaryLicence } elseif ($f.Name -eq 'THIRD-PARTY-NOTICES.txt') { 'NOASSERTION' } else { 'MIT' }
    $files += [ordered]@{
        SPDXID = $id; fileName = "./$rel"
        fileTypes = @($(if ($binary) { 'BINARY' } elseif ($f.Extension -in '.ps1') { 'SOURCE' } elseif ($f.Extension -in '.md', '.txt') { 'DOCUMENTATION' } else { 'OTHER' }))
        checksums = @([ordered]@{ algorithm = 'SHA1'; checksumValue = (Get-FileHash -LiteralPath $f.FullName -Algorithm SHA1).Hash.ToLowerInvariant() },
                      [ordered]@{ algorithm = 'SHA256'; checksumValue = (Get-FileHash -LiteralPath $f.FullName -Algorithm SHA256).Hash.ToLowerInvariant() })
        licenseConcluded = $licence; licenseInfoInFiles = @('NOASSERTION'); copyrightText = 'NOASSERTION' }
    $relationships += [ordered]@{ spdxElementId = $own; relationshipType = 'CONTAINS'; relatedSpdxElement = $id }
    if ($binary) {
        $hasWinrt = [Text.Encoding]::ASCII.GetString([IO.File]::ReadAllBytes($f.FullName)).Contains('WINRT_')
        if ($hasWinrt -ne ($f.Name -in $withWinrt)) { throw "$($f.Name): C++/WinRT $(if($hasWinrt){'found in it but not listed'}else{'listed but not found in it'}) (update `$withWinrt in sbom.ps1 and THIRD-PARTY-NOTICES.txt)" }
        $relationships += [ordered]@{ spdxElementId = $id; relationshipType = 'STATIC_LINK'; relatedSpdxElement = $llvm }
        $relationships += [ordered]@{ spdxElementId = $id; relationshipType = 'STATIC_LINK'; relatedSpdxElement = $mingw }
        if ($hasWinrt) { $relationships += [ordered]@{ spdxElementId = $id; relationshipType = 'STATIC_LINK'; relatedSpdxElement = $winrt } }
    }
}
$mingwText = ([IO.File]::ReadAllText($info.mingw_notices) -replace "`r`n", "`n").TrimEnd("`n")
$doc = [ordered]@{
    spdxVersion = 'SPDX-2.3'; dataLicense = 'CC0-1.0'; SPDXID = 'SPDXRef-DOCUMENT'
    name = "liquid-glass-$Version"
    documentNamespace = "$site/spdx/liquid-glass-$Version-$Commit"
    creationInfo = [ordered]@{ created = [DateTime]::UtcNow.ToString('yyyy-MM-ddTHH:mm:ssZ'); creators = @('Tool: liquid-glass tools/release/sbom.ps1')
        comment = "Built from commit $Commit with $($info.compiler)$(if($info.windhawk){" (Windhawk $($info.windhawk)'s compiler)"}), target $($info.target), linked $($info.link)." }
    documentDescribes = @($own)
    packages = @(
        [ordered]@{ SPDXID = $own; name = 'Liquid Glass'; versionInfo = $Version; packageFileName = $zipName
            downloadLocation = "$site/releases/download/v$Version/$zipName"; homepage = $site; sourceInfo = "Built from $site at commit $Commit."
            filesAnalyzed = $false; primaryPackagePurpose = 'APPLICATION'
            checksums = @([ordered]@{ algorithm = 'SHA256'; checksumValue = (Get-FileHash -LiteralPath $Zip -Algorithm SHA256).Hash.ToLowerInvariant() })
            licenseConcluded = 'MIT'; licenseDeclared = 'MIT'; copyrightText = 'NOASSERTION'; supplier = 'NOASSERTION'
            externalRefs = @([ordered]@{ referenceCategory = 'PACKAGE-MANAGER'; referenceType = 'purl'; referenceLocator = "pkg:github/Septuagint0201/liquid-glass-windows@v$Version" }) }
        [ordered]@{ SPDXID = $llvm; name = 'LLVM runtime libraries (libc++, libc++abi, libunwind, compiler-rt builtins)'; versionInfo = $info.clang
            downloadLocation = 'https://github.com/llvm/llvm-project'; homepage = 'https://llvm.org'; filesAnalyzed = $false; primaryPackagePurpose = 'LIBRARY'
            licenseConcluded = 'Apache-2.0 WITH LLVM-exception'; licenseDeclared = 'Apache-2.0 WITH LLVM-exception'; copyrightText = 'NOASSERTION'; supplier = 'Organization: LLVM Project' }
        [ordered]@{ SPDXID = $mingw; name = 'MinGW-w64 runtime'; versionInfo = $info.mingw_w64
            downloadLocation = 'https://sourceforge.net/projects/mingw-w64/'; homepage = 'https://www.mingw-w64.org'; filesAnalyzed = $false; primaryPackagePurpose = 'LIBRARY'
            licenseConcluded = 'LicenseRef-MinGW-w64-runtime'; licenseDeclared = 'LicenseRef-MinGW-w64-runtime'; copyrightText = 'NOASSERTION'; supplier = 'Organization: mingw-w64 project' }
        [ordered]@{ SPDXID = $winrt; name = 'C++/WinRT'; versionInfo = $info.cppwinrt
            downloadLocation = 'https://github.com/microsoft/cppwinrt'; homepage = 'https://github.com/microsoft/cppwinrt'; filesAnalyzed = $false; primaryPackagePurpose = 'LIBRARY'
            licenseConcluded = 'MIT'; licenseDeclared = 'MIT'; copyrightText = 'Copyright (c) Microsoft Corporation.'; supplier = 'Organization: Microsoft Corporation' })
    files = @($files)
    hasExtractedLicensingInfos = @([ordered]@{ licenseId = 'LicenseRef-MinGW-w64-runtime'; name = 'MinGW-w64 runtime licensing'
        extractedText = $mingwText; comment = "COPYING.MinGW-w64-runtime.txt from the compiler's mingw-w64 $($info.mingw_w64)." })
    relationships = @($relationships) }
[IO.File]::WriteAllText($Out, ($doc | ConvertTo-Json -Depth 8), [Text.UTF8Encoding]::new($false))
"  SBOM: $Out ($($files.Count) files, $(@($files | Where-Object { $_.fileTypes -contains 'BINARY' }).Count) binaries)"
