#Requires -Version 7
<#
Signs a release's SHA256SUMS (2026-12-20) with the owner's release key: an SSH key that only signs releases, kept by
the owner outside the repository. Its public half is release-signing/allowed_signers, under the name
liquid-glass-release. ssh-keygen asks for the key's passphrase. The new SHA256SUMS.sig is then verified against
allowed_signers, as someone who downloaded the release would verify it (README.md, "Checking a download").
  sign.ps1 [-Version <v>] [-Key <private key file>]
Nothing is published.
#>
[CmdletBinding()]
param([string]$Version, [string]$Key = (Join-Path $HOME '.ssh\liquid-glass-release'))
Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
$repo = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
if (-not $Version) { $Version = (Get-Content -LiteralPath (Join-Path $repo 'VERSION') -Raw).Trim() }
$dir = Join-Path $repo "out\release\$Version"
$sums = Join-Path $dir 'SHA256SUMS'
$signers = Join-Path $repo 'release-signing\allowed_signers'
$sshKeygen = Join-Path $env:SystemRoot 'System32\OpenSSH\ssh-keygen.exe'
if (-not (Test-Path -LiteralPath $sshKeygen)) { $sshKeygen = 'ssh-keygen' }
foreach ($f in $sums, $Key, $signers) { if (-not (Test-Path -LiteralPath $f -PathType Leaf)) { throw "not found: $f" } }
# The sums must still describe the files beside them.
foreach ($line in Get-Content -LiteralPath $sums) {
    if ($line -notmatch '^([0-9a-f]{64})  (\S+)$') { throw "SHA256SUMS line not understood: $line" }
    $file = Join-Path $dir $Matches[2]
    if (-not (Test-Path -LiteralPath $file)) { throw "SHA256SUMS names $($Matches[2]), which is not in $dir" }
    if ((Get-FileHash -LiteralPath $file).Hash.ToLowerInvariant() -ne $Matches[1]) { throw "$($Matches[2]) changed after SHA256SUMS was written: build again" }
    "  $($Matches[2]): matches"
}
$sig = "$sums.sig"
if (Test-Path -LiteralPath $sig) { Remove-Item -LiteralPath $sig }
& $sshKeygen -Y sign -f $Key -n file $sums
if ($LASTEXITCODE -or -not (Test-Path -LiteralPath $sig)) { throw 'ssh-keygen did not sign SHA256SUMS' }
# Verify as a downloader would: ssh-keygen reads the signed file on standard input.
$p = Start-Process -FilePath $sshKeygen -ArgumentList @('-Y', 'verify', '-f', "`"$signers`"", '-I', 'liquid-glass-release', '-n', 'file', '-s', "`"$sig`"") `
    -RedirectStandardInput $sums -NoNewWindow -Wait -PassThru
if ($p.ExitCode) { Remove-Item -LiteralPath $sig; throw 'the new signature does not verify against release-signing\allowed_signers: is -Key the release key?' }
"signed and verified: $sig"
