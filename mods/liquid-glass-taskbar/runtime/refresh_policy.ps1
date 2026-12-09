function Assert-LgRefreshScope {
    param([int]$FramesPerSecond,[bool]$HighRefresh,[int]$Seconds,[string]$Mode,
        [bool]$Steady,[bool]$ExerciseControls,[bool]$DualDisplay,[bool]$AutoHide,[bool]$PendingHigh=$false)
    if($PendingHigh -and !$HighRefresh){throw 'Pending high-refresh requires the explicit high-refresh scope'}
    if(!$HighRefresh){if($FramesPerSecond -notin @(30,60,120,144,240)){throw 'Default runtime supports 30/60/120/144/240 fps'};return}
    if($FramesPerSecond -notin @(30,60,120,144,240) -or $Seconds -lt 30 -or $Seconds -gt 120 -or
        $Mode -ne 'review' -or !$Steady -or $ExerciseControls -or $DualDisplay -or $AutoHide){
        throw 'High-refresh pilot requires a single-display steady review, 30..120 seconds, and a supported cap'
    }
}
function Assert-LgRefreshBuild {
    param([Parameter(Mandatory)]$Build,[bool]$HighRefresh,[bool]$PendingHigh=$false,[bool]$CreditLive=$false,[bool]$CreditNative=$false)
    if($PendingHigh -and !$HighRefresh){throw 'Pending high-refresh requires HighRefresh'}
    $isNativeCredit=($null -ne $Build.PSObject.Properties['credit_native'] -and [bool]$Build.credit_native)
    if($isNativeCredit -ne $CreditNative -or ($CreditNative -and (!$HighRefresh -or $PendingHigh -or $CreditLive -or $Build.owned_only -or $Build.credit_shadow_schema -ne 1 -or $Build.credit_profile_schema -ne 1))){throw 'Native credit build requires exclusive explicit audited experiment scope'}
    $isCredit=($null -ne $Build.PSObject.Properties['credit_live'] -and [bool]$Build.credit_live)
    if($isCredit -ne $CreditLive -or ($CreditLive -and (!$HighRefresh -or $PendingHigh -or !$Build.owned_only -or $Build.credit_shadow_schema -ne 1))){throw 'Owned credit build requires exclusive explicit experiment scope'}
    $isHigh=($null -ne $Build.PSObject.Properties['high_refresh'] -and [bool]$Build.high_refresh)
    if($isHigh -ne $HighRefresh){throw 'High-refresh build and explicit experiment switch must agree'}
    $version=if($CreditNative){9}elseif($CreditLive){8}elseif($PendingHigh){7}elseif($HighRefresh){6}else{10}
    # Default channel 11 adds the glass style block, 12 the diagnostics release status, 13 the
    # quality profile status, 14 the style's backdrop key and backdrop status, 15 backdrop_recording,
    # 16 the style's fake_tint key (2026-12-02); earlier default builds remain channel 10.
    $allowed=if($version -eq 10){@(10,11,12,13,14,15,16)}else{@($version)}
    if($Build.channel_version -notin $allowed){throw 'Unexpected runtime channel version'}
    if($HighRefresh -and (!$Build.profile -or $Build.latest_capture -or ([bool]$Build.pending_frame -ne $PendingHigh) -or
        $Build.dual_display -or $Build.auto_hide -or $Build.dispatch_interval_ms -ne 4 -or
        $null -eq $Build.PSObject.Properties['rendering_event'] -or !$Build.rendering_event)){
        throw 'High-refresh build must match the isolated Profile experiment and selected pacing policy'
    }
}
