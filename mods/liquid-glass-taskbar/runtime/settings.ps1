# Local preview preferences. Capture consent and diagnostics ownership are never persisted.
function Assert-LgPreferences {
    param([Parameter(Mandatory)]$Value)
    $names=@($Value.PSObject.Properties.Name | Sort-Object)
    if(($names -join ',') -ne 'framesPerSecond,schema,sessionSeconds'){throw 'Unknown or missing preference fields'}
    foreach($name in $names){if($Value.$name -isnot [int] -and $Value.$name -isnot [long]){throw "Preference $name must be an integer"}}
    if($Value.schema -ne 1){throw 'Unsupported preference schema'}
    if($Value.framesPerSecond -notin @(30,60,120,144,240)){throw 'framesPerSecond must be 30, 60, 120, 144 or 240'}
    if($Value.sessionSeconds -lt 15 -or $Value.sessionSeconds -gt 14400){throw 'sessionSeconds must be 15..14400'}
}
function Read-LgPreferences {
    param([Parameter(Mandatory)][string]$Path)
    if(![IO.Path]::IsPathFullyQualified($Path)){throw 'Preferences need an absolute path'}
    if(!(Test-Path -LiteralPath $Path)){return [pscustomobject]@{schema=1;framesPerSecond=30;sessionSeconds=3600}}
    if((Get-Item -LiteralPath $Path).Length -gt 4096){throw 'Preferences exceed size limit'}
    $value=Get-Content -Raw -LiteralPath $Path | ConvertFrom-Json -ErrorAction Stop
    Assert-LgPreferences $value
    return $value
}
function Write-LgPreferences {
    param([Parameter(Mandatory)][string]$Path,[Parameter(Mandatory)]$Value)
    Assert-LgPreferences $Value
    if(![IO.Path]::IsPathFullyQualified($Path)){throw 'Preferences need an absolute path'}
    $directory=[IO.Path]::GetDirectoryName($Path)
    [IO.Directory]::CreateDirectory($directory) | Out-Null
    $temporary=Join-Path $directory ([guid]::NewGuid().ToString('N')+'.tmp')
    try {
        $bytes=[Text.UTF8Encoding]::new($false).GetBytes(($Value | ConvertTo-Json)+[Environment]::NewLine)
        $stream=[IO.File]::Open($temporary,[IO.FileMode]::CreateNew,[IO.FileAccess]::Write,[IO.FileShare]::None)
        try {$stream.Write($bytes,0,$bytes.Length); $stream.Flush($true)} finally {$stream.Dispose()}
        if([IO.File]::Exists($Path)){[IO.File]::Replace($temporary,$Path,[NullString]::Value)}else{[IO.File]::Move($temporary,$Path)}
    } finally {if([IO.File]::Exists($temporary)){[IO.File]::Delete($temporary)}}
}
