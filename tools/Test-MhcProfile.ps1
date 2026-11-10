# Development-only MHC2 comparison. The app has no dependency on PowerShell.
# A separate hidden process restores the association on timeout or parent exit.
param(
    [ValidateSet('Inspect', 'Snapshot', 'Test', 'Guardian')][string]$Mode = 'Inspect',
    [string]$ProfileFile,
    [string]$Journal,
    [int]$ParentPid = 0,
    [ValidateRange(5, 20)][int]$Seconds = 12
)
$ErrorActionPreference = 'Stop'
Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
public static class MhcComparisonApi
{
    [StructLayout(LayoutKind.Sequential)] public struct Luid { public uint LowPart; public int HighPart; }
    [DllImport("mscms.dll", ExactSpelling=true)] public static extern int ColorProfileGetDisplayUserScope(Luid adapter, uint source, out int scope);
    [DllImport("mscms.dll", ExactSpelling=true, CharSet=CharSet.Unicode, SetLastError=true)] public static extern bool WcsSetUsePerUserProfiles(string device, uint deviceClass, bool enabled);
    [DllImport("mscms.dll", ExactSpelling=true)] public static extern int ColorProfileGetDisplayDefault(int scope, Luid adapter, uint source, int type, int subtype, out IntPtr name);
    [DllImport("mscms.dll", ExactSpelling=true, CharSet=CharSet.Unicode)] public static extern int ColorProfileAddDisplayAssociation(int scope, string name, Luid adapter, uint source, bool makeDefault, bool advanced);
    [DllImport("mscms.dll", ExactSpelling=true, CharSet=CharSet.Unicode)] public static extern int ColorProfileRemoveDisplayAssociation(int scope, string name, Luid adapter, uint source, bool advanced);
    [DllImport("mscms.dll", ExactSpelling=true, CharSet=CharSet.Unicode)] public static extern int ColorProfileSetDisplayDefaultAssociation(int scope, string name, int type, int subtype, Luid adapter, uint source);
    [DllImport("mscms.dll", ExactSpelling=true, CharSet=CharSet.Unicode, SetLastError=true)] public static extern bool InstallColorProfileW(IntPtr machine, string profile);
    [DllImport("mscms.dll", ExactSpelling=true, CharSet=CharSet.Unicode, SetLastError=true)] public static extern bool UninstallColorProfileW(IntPtr machine, string profile, bool delete);
    [DllImport("mscms.dll", ExactSpelling=true, CharSet=CharSet.Unicode, SetLastError=true)] public static extern bool GetColorDirectoryW(IntPtr machine, System.Text.StringBuilder directory, ref uint size);
    [DllImport("kernel32.dll")] public static extern IntPtr LocalFree(IntPtr pointer);
    [DllImport("gdi32.dll", CharSet=CharSet.Unicode)] public static extern IntPtr CreateDCW(string driver, string device, string output, IntPtr mode);
    [DllImport("gdi32.dll")] public static extern bool DeleteDC(IntPtr dc);
    [DllImport("gdi32.dll")] public static extern bool GetDeviceGammaRamp(IntPtr dc, [Out] byte[] ramp);
    [DllImport("gdi32.dll")] public static extern bool SetDeviceGammaRamp(IntPtr dc, byte[] ramp);
}
'@
$projectRoot = Split-Path -Parent $PSScriptRoot
$diagnostic = Join-Path $projectRoot 'build-native\LutDiagnostic.exe'
function Adapter($state) {
    $adapter = New-Object MhcComparisonApi+Luid
    $adapter.LowPart = [uint32]$state.AdapterLow
    $adapter.HighPart = [int]$state.AdapterHigh
    return $adapter
}
function Check-Result([int]$status, [string]$operation) {
    if ($status -lt 0) { throw ('{0}: HRESULT 0x{1:X8}' -f $operation,$status) }
}
function Default-Profile($state, [int]$subtype) {
    $pointer = [IntPtr]::Zero
    $status = [MhcComparisonApi]::ColorProfileGetDisplayDefault([int]$state.Scope,(Adapter $state),[uint32]$state.Source,0,$subtype,[ref]$pointer)
    try {
        if ($status -eq -2147024894) { return $null } # ERROR_FILE_NOT_FOUND: genuinely absent.
        Check-Result $status 'Read profile default'
        if ($pointer -eq [IntPtr]::Zero) { throw 'Profile query returned no name' }
        return [Runtime.InteropServices.Marshal]::PtrToStringUni($pointer)
    } finally {
        if ($pointer -ne [IntPtr]::Zero) { $null = [MhcComparisonApi]::LocalFree($pointer) }
    }
}
function Read-Display {
    $lines = & $diagnostic --report
    if ($LASTEXITCODE -ne 0) { throw 'Display report failed' }
    $sources = @($lines | Where-Object { $_ -match '^Source ' })
    $outputs = @($lines | Where-Object { $_ -match '^  Output:' })
    if ($sources.Count -ne 1 -or $outputs.Count -ne 1 -or $outputs[0] -notmatch 'LG TV SSCR2') {
        throw 'This comparison requires the LG as the only active display'
    }
    if (-not ($sources[0] -match '^Source (.+) \[adapter=(-?\d+):(\d+), source ID=(\d+)\]$')) { throw 'Unrecognized display identity' }
    $state = [ordered]@{ Display=$Matches[1]; AdapterHigh=[int]$Matches[2]; AdapterLow=[uint32]$Matches[3]; Source=[uint32]$Matches[4]; Scope=0 }
    if (-not ($lines | Where-Object { $_ -match 'Advanced Color supported=1, enabled=1' })) { throw 'The LG must be in Windows HDR mode' }
    $scope = 0
    Check-Result ([MhcComparisonApi]::ColorProfileGetDisplayUserScope((Adapter $state),$state.Source,[ref]$scope)) 'Read selected profile scope'
    if ($scope -ne 0 -and $scope -ne 1) { throw 'Unknown profile scope' }
    $state.Scope = $scope
    $identity = @($lines | Where-Object { $_ -match '^  Identity:' })
    if ($identity.Count -ne 1 -or $identity[0] -notmatch '#([^#]+)#([^#]+)#') { throw 'Cannot identify the monitor profile driver' }
    $key = 'Registry::HKEY_LOCAL_MACHINE\SYSTEM\CurrentControlSet\Enum\DISPLAY\'+$Matches[1]+'\'+$Matches[2]
    $state.Driver = (Get-ItemProperty -LiteralPath $key -Name Driver).Driver
    $state.Standard = Default-Profile $state 7
    $state.Advanced = Default-Profile $state 8
    $dc = [MhcComparisonApi]::CreateDCW('DISPLAY',$state.Display,$null,[IntPtr]::Zero)
    if ($dc -eq [IntPtr]::Zero) { throw 'Cannot open the LG display for a calibration snapshot' }
    try {
        $ramp = New-Object byte[] 1536
        if (-not [MhcComparisonApi]::GetDeviceGammaRamp($dc,$ramp)) { throw 'Cannot snapshot current gamma ramp' }
        $state.Ramp = [Convert]::ToBase64String($ramp)
    } finally { $null = [MhcComparisonApi]::DeleteDC($dc) }
    return [pscustomobject]$state
}
function Restore-Gamma($state) {
    $dc = [MhcComparisonApi]::CreateDCW('DISPLAY',$state.Display,$null,[IntPtr]::Zero)
    if ($dc -eq [IntPtr]::Zero) { throw 'Cannot reopen the display for gamma restoration' }
    try {
        $ramp = [Convert]::FromBase64String($state.Ramp)
        if (-not [MhcComparisonApi]::SetDeviceGammaRamp($dc,$ramp)) { throw 'Gamma-ramp restoration was rejected' }
    } finally { $null = [MhcComparisonApi]::DeleteDC($dc) }
}
function Read-Gamma($state) {
    $dc = [MhcComparisonApi]::CreateDCW('DISPLAY',$state.Display,$null,[IntPtr]::Zero)
    if ($dc -eq [IntPtr]::Zero) { throw 'Cannot reopen the display for gamma verification' }
    try {
        $ramp = New-Object byte[] 1536
        if (-not [MhcComparisonApi]::GetDeviceGammaRamp($dc,$ramp)) { throw 'Cannot verify restored gamma' }
        return [Convert]::ToBase64String($ramp)
    } finally { $null = [MhcComparisonApi]::DeleteDC($dc) }
}
function Restore-State($state) {
    $current = Read-Display
    if ($current.AdapterHigh -ne $state.AdapterHigh -or $current.AdapterLow -ne $state.AdapterLow -or $current.Source -ne $state.Source -or $current.Driver -ne $state.Driver) {
        throw 'Display identity/mode changed; restoration requires inspection'
    }
    $active = Default-Profile $state 8
    if ($active -and $active -ne $state.NewProfile -and $active -ne $state.NeutralProfile -and $active -ne $state.Advanced) {
        throw 'Another application changed the profile; refusing to overwrite its choice'
    }
    $neutralized = $false
    if ($state.NeutralProfile -and $current.Scope -eq $state.Scope -and $active -eq $state.NewProfile) {
        # Explicitly clear a nonidentity hardware matrix before leaving MHC2.
        # Merely deleting a profile association is not proof of a neutral CSC.
        Check-Result ([MhcComparisonApi]::ColorProfileAddDisplayAssociation($state.Scope,$state.NeutralProfile,(Adapter $state),$state.Source,$true,$true)) 'Associate neutral restoration profile'
        Check-Result ([MhcComparisonApi]::ColorProfileSetDisplayDefaultAssociation($state.Scope,$state.NeutralProfile,0,8,(Adapter $state),$state.Source)) 'Select neutral restoration matrix'
        if ((Default-Profile $state 8) -ne $state.NeutralProfile) { throw 'Neutral restoration profile was not confirmed' }
        Start-Sleep -Milliseconds 100
        $neutralized = $true
    }
    # Leave the active MHC2 profile before removing its association. Restore
    # the old gamma immediately, rather than after diagnostic queries/waits.
    if ($state.OriginalScope -ne $state.Scope) {
        if (-not [MhcComparisonApi]::WcsSetUsePerUserProfiles($state.Driver,0x6d6e7472,($state.OriginalScope -eq 1))) {
            throw 'Could not restore the original user/system profile preference'
        }
        Restore-Gamma $state
    }
    if ($state.Advanced) {
        Check-Result ([MhcComparisonApi]::ColorProfileSetDisplayDefaultAssociation($state.Scope,$state.Advanced,0,8,(Adapter $state),$state.Source)) 'Restore previous HDR profile'
    }
    $removed = [MhcComparisonApi]::ColorProfileRemoveDisplayAssociation($state.Scope,$state.NewProfile,(Adapter $state),$state.Source,$true)
    # An unsuccessful activation may leave no association to remove.
    if ($removed -lt 0 -and $removed -ne -2147024894 -and (Default-Profile $state 8) -eq $state.NewProfile) {
        Check-Result $removed 'Remove temporary HDR profile'
    }
    if ($state.NeutralProfile) {
        $neutralRemoved = [MhcComparisonApi]::ColorProfileRemoveDisplayAssociation($state.Scope,$state.NeutralProfile,(Adapter $state),$state.Source,$true)
        if ($neutralRemoved -lt 0 -and (Default-Profile $state 8) -eq $state.NeutralProfile) {
            Check-Result $neutralRemoved 'Remove neutral restoration profile'
        }
    }
    if ($state.OriginalScope -eq $state.Scope) { Restore-Gamma $state }
    if ((Default-Profile $state 7) -ne $state.Standard -or (Default-Profile $state 8) -ne $state.Advanced) {
        throw 'Restored profile defaults do not match the snapshot'
    }
    $current = Read-Display
    if ($current.Scope -ne $state.OriginalScope) { throw 'The restored profile scope could not be verified' }
    if ($current.Ramp -ne $state.Ramp) { Restore-Gamma $state }
    $cleaned = [MhcComparisonApi]::UninstallColorProfileW([IntPtr]::Zero,$state.NewProfile,$true)
    if ($state.NeutralProfile) {
        $cleaned = [MhcComparisonApi]::UninstallColorProfileW([IntPtr]::Zero,$state.NeutralProfile,$true) -and $cleaned
    }
    # Windows can deliver a delayed loader update after association changes.
    # Observe only this bounded cleanup interval; there is no idle polling.
    for ($attempt=0; $attempt -lt 20; $attempt++) {
        if ((Read-Gamma $state) -ne $state.Ramp) { Restore-Gamma $state }
        Start-Sleep -Milliseconds 50
    }
    if ((Read-Gamma $state) -ne $state.Ramp) { throw 'Gamma-ramp restoration could not be verified' }
    return [pscustomobject]@{ Restored=$true; NeutralMatrixSelected=$neutralized; InstalledFileRemoved=$cleaned; Standard=$state.Standard; Advanced=$state.Advanced }
}
if ($Mode -eq 'Inspect' -or $Mode -eq 'Snapshot') {
    $state = Read-Display
    if ($Mode -eq 'Snapshot') {
        if (-not $Journal -or (Test-Path -LiteralPath $Journal)) { throw 'Choose a new snapshot output path' }
        [IO.File]::WriteAllBytes([IO.Path]::GetFullPath($Journal),[Convert]::FromBase64String($state.Ramp))
    }
    $state | Select-Object Display,AdapterHigh,AdapterLow,Source,Scope,Standard,Advanced | ConvertTo-Json
    exit 0
}
if ($Mode -eq 'Guardian') {
    $state = Get-Content -LiteralPath $Journal -Raw | ConvertFrom-Json
    $ready = [Threading.EventWaitHandle]::OpenExisting($state.Event+'-ready')
    $armed = [Threading.EventWaitHandle]::OpenExisting($state.Event+'-armed')
    $stop = [Threading.EventWaitHandle]::OpenExisting($state.Event+'-stop')
    $done = [Threading.EventWaitHandle]::OpenExisting($state.Event+'-done')
    try {
        $null = $ready.Set()
        if ($armed.WaitOne(5000)) {
            $elapsed = [Diagnostics.Stopwatch]::StartNew()
            while ($elapsed.Elapsed.TotalSeconds -lt $state.Seconds) {
                if ($stop.WaitOne(100)) { break }
                if (-not (Get-Process -Id $ParentPid -ErrorAction SilentlyContinue)) { break }
            }
        }
        $result = Restore-State $state
        $result | ConvertTo-Json | Set-Content -LiteralPath ($Journal+'.result.json')
    } catch {
        [pscustomobject]@{ Restored=$false; Error=$_.Exception.Message } | ConvertTo-Json | Set-Content -LiteralPath ($Journal+'.result.json')
    } finally {
        $null = $done.Set()
        $ready.Dispose(); $armed.Dispose(); $stop.Dispose(); $done.Dispose()
    }
    exit 0
}
if (-not $ProfileFile) { throw 'Choose a prepared profile file' }
$profile = (Resolve-Path -LiteralPath $ProfileFile).Path
if ((Split-Path -Leaf $profile) -notmatch '^MonitorMage-Gamut-(Identity|P3-50|P3-100|Desaturate-90)(-WithGamma)?\.icc$') { throw 'This helper only accepts prepared comparison profiles' }
$state = Read-Display
if ($state.Advanced) { throw 'This experimental comparison does not replace an existing active HDR profile' }
$state | Add-Member NoteProperty OriginalScope $state.Scope
# The temporary association is per-user, with the user's original scope
# restored by the guardian. The system-wide profile lists are left alone.
$state.Scope = 1
$state.Standard = Default-Profile $state 7
$state.Advanced = Default-Profile $state 8
$state | Add-Member NoteProperty NewProfile (Split-Path -Leaf $profile)
$neutralFile = $null
$state | Add-Member NoteProperty NeutralProfile $null
if ($state.NewProfile -match 'P3-50|P3-100|Desaturate-90') {
    $state.NeutralProfile = $state.NewProfile -replace 'P3-50|P3-100|Desaturate-90','Identity'
    $neutralFile = Join-Path (Split-Path -Parent $profile) $state.NeutralProfile
    if (-not (Test-Path -LiteralPath $neutralFile)) { throw 'The matching identity restoration profile is required' }
}
$state | Add-Member NoteProperty Seconds $Seconds
$state | Add-Member NoteProperty Event ('Local\MonitorMage-MhcTest-'+$PID+'-'+[Guid]::NewGuid().ToString('N'))
$directory = New-Object Text.StringBuilder 32768
$size = [uint32]32768
if (-not [MhcComparisonApi]::GetColorDirectoryW([IntPtr]::Zero,$directory,[ref]$size)) { throw 'Cannot locate the installed color profiles' }
if (Test-Path -LiteralPath (Join-Path $directory.ToString() $state.NewProfile)) { throw 'A comparison profile is already installed; inspect it before continuing' }
if ($state.NeutralProfile -and (Test-Path -LiteralPath (Join-Path $directory.ToString() $state.NeutralProfile))) { throw 'The identity restoration profile is already installed; inspect it before continuing' }
if (-not $Journal) { $Journal = Join-Path $projectRoot ('reports\mhc-test-'+[DateTime]::Now.ToString('yyyyMMdd-HHmmss')+'-'+$PID+'.json') }
$Journal = [IO.Path]::GetFullPath($Journal)
if (Test-Path -LiteralPath $Journal) { throw 'The journal already exists' }
$state | ConvertTo-Json | Set-Content -LiteralPath $Journal
$events = @{}
foreach($suffix in @('ready','armed','stop','done')) { $events[$suffix] = [Threading.EventWaitHandle]::new($false,[Threading.EventResetMode]::ManualReset,$state.Event+'-'+$suffix) }
$installedNames = @(); $guarded = $false
try {
    if ($neutralFile) {
        if (-not [MhcComparisonApi]::InstallColorProfileW([IntPtr]::Zero,$neutralFile)) { throw 'Could not install the identity restoration profile' }
        $installedNames += $state.NeutralProfile
    }
    if (-not [MhcComparisonApi]::InstallColorProfileW([IntPtr]::Zero,$profile)) { throw ('Profile installation failed: '+[Runtime.InteropServices.Marshal]::GetLastWin32Error()) }
    $installedNames += $state.NewProfile
    $arguments = @('-NoProfile','-File',('"'+$PSCommandPath+'"'),'-Mode','Guardian','-Journal',('"'+$Journal+'"'),'-ParentPid',"$PID")
    $guardian = Start-Process -FilePath (Get-Process -Id $PID).Path -ArgumentList $arguments -WindowStyle Hidden -PassThru
    if (-not $events.ready.WaitOne(5000)) { throw 'The independent restoration process did not become ready' }
    $guarded = $true
    $null = $events.armed.Set()
    Write-Output ('APPLYING '+$state.NewProfile+' for up to '+$Seconds+' seconds; independent restoration is armed.')
    Check-Result ([MhcComparisonApi]::ColorProfileAddDisplayAssociation($state.Scope,$state.NewProfile,(Adapter $state),$state.Source,$true,$true)) 'Apply temporary HDR profile'
    Check-Result ([MhcComparisonApi]::ColorProfileSetDisplayDefaultAssociation($state.Scope,$state.NewProfile,0,8,(Adapter $state),$state.Source)) 'Select temporary HDR profile'
    $selected = Default-Profile $state 8
    if ($selected -ne $state.NewProfile) { throw ('Windows did not confirm the temporary profile association. Read back: '+$selected) }
    # Prepare the complete profile while its list is inactive, then switch
    # scope once. This avoids activating an intermediate uncorrected state.
    if (-not [MhcComparisonApi]::WcsSetUsePerUserProfiles($state.Driver,0x6d6e7472,$true)) { throw 'Could not temporarily select per-user profiles' }
    Write-Output 'Temporary profile association confirmed. Watch the picture now.'
    Read-Display | ConvertTo-Json | Set-Content -LiteralPath ($Journal+'.during.json')
    & (Join-Path $projectRoot 'build-native\MonitorMageGamutProbe.exe') | Set-Content -LiteralPath ($Journal+'.during-display.txt')
    if (-not $events.done.WaitOne(($Seconds+10)*1000)) { throw 'The restoration process did not report completion' }
    $result = Get-Content -LiteralPath ($Journal+'.result.json') -Raw | ConvertFrom-Json
    $result | ConvertTo-Json
    if (-not $result.Restored) { throw ('Restoration needs inspection: '+$result.Error) }
} finally {
    if ($guarded) {
        $null = $events.stop.Set()
        if (-not $events.done.WaitOne(5000)) { Write-Warning 'Independent restoration is still running; inspect the journal.' }
    } else {
        foreach($name in $installedNames) { $null = [MhcComparisonApi]::UninstallColorProfileW([IntPtr]::Zero,$name,$true) }
    }
    foreach($event in $events.Values) { $event.Dispose() }
}
