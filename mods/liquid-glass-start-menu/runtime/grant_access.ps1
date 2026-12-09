#Requires -Version 7
<#
Lets Start, Search and the shell experience hosts read a shell glass build folder (2026-12-04, for the release zip).
Those hosts are app containers: they can load shell_glass_tap.dll only from a folder their app-container identities
may read. build.ps1 grants that on the PC that builds; a folder copied or extracted elsewhere loses it, so run this
once on the extracted folder (no elevation needed for a folder you own). It adds read-and-execute for the three
app containers and changes nothing else.
#>
[CmdletBinding()]
param([Parameter(Mandatory)][string]$Directory)
$ErrorActionPreference = 'Stop'
$folder = (Resolve-Path -LiteralPath $Directory).Path
foreach ($f in 'shell_glass_host.exe', 'shell_glass_tap.dll') {
    if (-not (Test-Path -LiteralPath (Join-Path $folder $f))) { throw "$folder is not a shell glass build ($f missing)" }
}
Add-Type -Namespace LgShellGrant -Name Native -MemberDefinition @'
[DllImport("userenv.dll", CharSet=CharSet.Unicode)] public static extern int DeriveAppContainerSidFromAppContainerName(string name, out IntPtr sid);
[DllImport("advapi32.dll", CharSet=CharSet.Unicode)] public static extern bool ConvertSidToStringSidW(IntPtr sid, out IntPtr text);
'@
foreach ($family in 'microsoft.windows.startmenuexperiencehost_cw5n1h2txyewy', 'microsoftwindows.client.cbs_cw5n1h2txyewy', 'microsoft.windows.shellexperiencehost_cw5n1h2txyewy') {
    $sid = [IntPtr]::Zero
    if ([LgShellGrant.Native]::DeriveAppContainerSidFromAppContainerName($family, [ref]$sid) -ne 0) { throw "No app-container identity for $family" }
    $text = [IntPtr]::Zero; [void][LgShellGrant.Native]::ConvertSidToStringSidW($sid, [ref]$text)
    $value = [Runtime.InteropServices.Marshal]::PtrToStringUni($text)
    & icacls $folder /grant "*${value}:(OI)(CI)(RX)" | Out-Null
    if ($LASTEXITCODE -ne 0) { throw "Granting read access failed for $family" }
    "read access for $family"
}
