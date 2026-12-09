# A newly recovered process is not continuity of the original process lifetime.
function Assert-LgProcessContinuity {
    param([int]$ExpectedId,[datetime]$ExpectedStart,$Observed)
    if(!$Observed -or !$Observed.PSObject.Properties['Id'] -or !$Observed.PSObject.Properties['StartTime'] -or
        !$Observed.PSObject.Properties['Responding'] -or $null -eq $Observed.StartTime -or
        $Observed.Responding -isnot [bool] -or !$Observed.Responding -or
        $Observed.Id -ne $ExpectedId -or ([datetime]$Observed.StartTime).ToUniversalTime() -ne $ExpectedStart.ToUniversalTime()){
        throw "Process lifetime or responsiveness lost: expected PID $ExpectedId"
    }
}

function Watch-LgTaskbarContinuity {
    param([Parameter(Mandatory)][int]$ExpectedHostId,
        [Parameter(Mandatory)][datetime]$ExpectedHostStart,
        [int]$ExpectedConsumerId=0,[datetime]$ExpectedConsumerStart=[datetime]::MinValue,
        [ValidateRange(5,120)][int]$Seconds=30,
        [Parameter(Mandatory)][string]$JournalPath)
    if(![IO.Path]::IsPathFullyQualified($JournalPath) -or (Test-Path -LiteralPath $JournalPath)){throw 'Continuity journal must be a new absolute path'}
    if($ExpectedHostId -le 0 -or $ExpectedConsumerId -lt 0 -or
       ($ExpectedConsumerId -gt 0 -and $ExpectedConsumerStart -eq [datetime]::MinValue)){throw 'Complete expected process identities are required'}
    . (Join-Path $PSScriptRoot '../taskbar_shell.ps1')
    $clock=[Diagnostics.Stopwatch]::StartNew();$count=0
    do {
        $hostProcess=$null;$consumer=$null;$discoveryError=$null
        try {
            $hostProcess=Get-LgTaskbarShellProcess
            if($ExpectedConsumerId){$consumer=Get-Process -Id $ExpectedConsumerId -ErrorAction Stop}
        }catch{$discoveryError=$_.Exception.Message}
        $hostWitness=if($hostProcess){[pscustomobject]@{Id=$hostProcess.Id;StartTime=$hostProcess.StartTime.ToUniversalTime().ToString('o');Responding=[bool]$hostProcess.Responding}}else{$null}
        $consumerWitness=if($consumer){[pscustomobject]@{Id=$consumer.Id;StartTime=$consumer.StartTime.ToUniversalTime().ToString('o');Responding=[bool]$consumer.Responding}}else{$null}
        $sample=[ordered]@{schema=1;utc=[datetime]::UtcNow.ToString('o');elapsed_seconds=$clock.Elapsed.TotalSeconds;
            host_process=$hostWitness;consumer_process=$consumerWitness;discovery_error=$discoveryError}
        [IO.File]::AppendAllText($JournalPath,($sample|ConvertTo-Json -Depth 4 -Compress)+[Environment]::NewLine,[Text.UTF8Encoding]::new($false));$count++
        if($discoveryError){throw "Taskbar continuity discovery failed: $discoveryError"}
        Assert-LgProcessContinuity -ExpectedId $ExpectedHostId -ExpectedStart $ExpectedHostStart -Observed $hostWitness
        if($ExpectedConsumerId){Assert-LgProcessContinuity -ExpectedId $ExpectedConsumerId -ExpectedStart $ExpectedConsumerStart -Observed $consumerWitness}
        if($clock.Elapsed.TotalSeconds -ge $Seconds){break}
        Start-Sleep -Milliseconds ([int][Math]::Max(1,[Math]::Min(5000,[Math]::Ceiling(($Seconds-$clock.Elapsed.TotalSeconds)*1000))))
    }while($true)
    [pscustomobject]@{result='PASS';requested_seconds=$Seconds;observed_seconds=$clock.Elapsed.TotalSeconds;samples=$count;
        host_pid=$ExpectedHostId;consumer_pid=$ExpectedConsumerId;scope='same_process_lifetimes_and_responsiveness';visual_review='UNCONFIRMED'}
}
