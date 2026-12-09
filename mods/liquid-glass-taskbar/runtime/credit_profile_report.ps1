# One atomic final profile snapshot. Transport counters use signed 64-bit words.
function ConvertFrom-LgCreditProfile {
    param([Parameter(Mandatory)][string]$Text,[ValidateRange(1,2)][int]$ExpectedSlots=1,
        [ValidateRange(1,240)][int]$Cap=240,[ValidateRange(0,10000)][int]$ExpectedGeneration=1)
    $lines=@($Text -split '\r?\n')
    foreach($prefix in @('profile_credit ','profile_schedule ','profile_counts ')){
        if(@($lines | Where-Object {$_.StartsWith($prefix,[StringComparison]::Ordinal)}).Count -ne 2){throw "Incomplete slot set: $prefix"}
    }
    function Row([string]$Prefix){
        $found=@($lines | Where-Object {$_.StartsWith($Prefix,[StringComparison]::Ordinal)})
        if($found.Count -ne 1){throw "Expected one credit profile record: $Prefix"}
        $r=@{}
        foreach($m in [regex]::Matches($found[0],'(?:^|\s)([a-zA-Z0-9_]+)=([^\s]+)')){
            $key=$m.Groups[1].Value;if($r.ContainsKey($key)){throw "Duplicate credit field: $key"};$r[$key]=$m.Groups[2].Value
        }
        return $r
    }
    function N($r,[string]$key){
        $v=0L
        if(!$r.ContainsKey($key) -or $r[$key] -notmatch '^\d+$' -or
            ![long]::TryParse($r[$key],[ref]$v) -or $v -lt 0){throw "Invalid credit counter: $key"}
        # Exact arithmetic for sums near the transport bound, no float rounding.
        return [decimal]$v
    }
    $p=Row 'profile_enabled='
    if((N $p 'profile_enabled') -ne 1){throw 'Credit profile disabled'}
    $dispatch=Row 'profile_dispatch '
    if($dispatch.scope -ne 'session' -or (N $dispatch 'detached') -ne 1 -or
        (N $dispatch 'rendering') -le 0 -or (N $dispatch 'timer') -le 0){throw 'Credit callback cleanup missing'}
    $keys=@('schema','generation','closed','ticks','actual','unique_sequences','actual_unique',
        'replaced_unattempted','tail_unattempted','duplicate_grants','invalid_identity',
        'credit_grants','credit_held','credit_unique','credit_replaced','credit_tail',
        'credit_candidate_only','credit_actual_only','credit_errors','credit_min_gap_100ns')
    $records=@()
    foreach($slot in 0,1){
        $row=Row "profile_credit slot=$slot ";$s=Row "profile_schedule slot=$slot ";$counts=Row "profile_counts slot=$slot "
        if($row.scope -ne 'generation' -or $s.scope -ne 'generation'){throw 'Credit generation scope missing'}
        $c=[ordered]@{};foreach($key in $keys){$c[$key]=N $row $key}
        if($slot -ge $ExpectedSlots){
            foreach($key in $keys){if($c[$key] -ne 0){throw 'Unexpected credit state in unused slot'}}
            foreach($key in $s.Keys){if($key -notin @('slot','scope') -and (N $s $key) -ne 0){throw 'Unexpected schedule in unused slot'}}
            foreach($key in @('attempts','presented','busy','query_init_failed')){if((N $counts $key) -ne 0){throw 'Unexpected Present in unused slot'}}
            continue
        }
        if($c.schema -ne 1 -or $c.closed -ne 1 -or $c.generation -le 0 -or
            ($ExpectedGeneration -and $c.generation -ne $ExpectedGeneration)){throw 'Credit generation not complete or unexpected restart'}
        foreach($key in @('duplicate_grants','invalid_identity','credit_candidate_only','credit_actual_only','credit_errors')){
            if($c[$key] -ne 0){throw "Credit audit failed: $key"}
        }
        $polls=N $s 'polls';$warmup=N $s 'warmup';$fresh=N $s 'fresh';$freshWarmup=N $s 'fresh_warmup'
        $grant=N $s 'granted';$held=N $s 'held_grants';$freshGrants=N $s 'fresh_grants'
        if($c.ticks -le 0 -or $c.actual -le 1 -or $c.ticks -ne $polls-$warmup -or
            $polls -ne $warmup+(N $s 'no_fresh')+(N $s 'paced')+$grant -or
            $fresh -ne $freshWarmup+(N $s 'paced')+$freshGrants -or
            $c.unique_sequences -ne $fresh-$freshWarmup -or $c.actual -ne $grant -or
            $grant -ne $held+$freshGrants -or $c.credit_held -ne $held -or
            $c.actual -ne $c.actual_unique -or $c.actual -ne $c.credit_grants -or $c.actual -ne $c.credit_unique -or
            $c.tail_unattempted -gt 1 -or $c.tail_unattempted -ne $c.credit_tail -or
            $c.replaced_unattempted -ne $c.credit_replaced -or
            $c.unique_sequences -ne $c.actual_unique+$c.replaced_unattempted+$c.tail_unattempted -or
            $c.credit_min_gap_100ns -lt [decimal][math]::Ceiling(5000000.0/$Cap) -or
            (N $s 'poll_errors') -ne 0 -or (N $s 'duplicate_attempts') -ne 0 -or
            (N $counts 'attempts') -ne $grant -or (N $counts 'presented') -ne $grant -or
            (N $counts 'busy') -ne 0 -or (N $counts 'query_init_failed') -ne 0){throw 'Credit schedule/Present partition failed'}
        $records+=[pscustomobject]$c
    }
    [pscustomobject]@{schema=1;collection='PASS';slots=$records;native_performance_acceptance='OPEN'}
}
