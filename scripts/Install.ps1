[CmdletBinding()]
param(
    [string]$SourceDirectory = '',
    [string]$InstallDirectory = (Join-Path $env:LOCALAPPDATA 'AMSMTCFix')
)

$ErrorActionPreference = 'Stop'
[Console]::OutputEncoding = New-Object Text.UTF8Encoding($false)

function Assert-SessionUser {
    $currentSid = [Security.Principal.WindowsIdentity]::GetCurrent().User.Value
    $sessionId = (Get-Process -Id $PID).SessionId
    $shells = @(Get-CimInstance Win32_Process -Filter "Name = 'explorer.exe' AND SessionId = $sessionId" -ErrorAction Stop)
    if ($shells.Count -eq 0) {
        throw 'Cannot verify desktop user session (explorer.exe not found).'
    }
    foreach ($shell in $shells) {
        $owner = Invoke-CimMethod -InputObject $shell -MethodName GetOwnerSid -ErrorAction Stop
        if (-not $owner -or $owner.ReturnValue -ne 0 -or -not $owner.Sid) {
            throw 'Cannot verify desktop user SID.'
        }
        $ownerSid = (New-Object Security.Principal.SecurityIdentifier -ArgumentList $owner.Sid).Value
        if ($ownerSid -ne $currentSid) {
            throw 'Running account differs from current desktop user. Run directly as the account using Apple Music (without UAC elevation to another account).'
        }
    }
}

function Assert-NotReparsePoint([string]$Path) {
    if (Test-Path -LiteralPath $Path) {
        $item = Get-Item -LiteralPath $Path -Force
        if (($item.Attributes -band [IO.FileAttributes]::ReparsePoint) -ne 0) {
            throw "Refusing to operate on symlink/junction path: $Path"
        }
    }
}

function Resolve-PayloadDirectory([string]$Requested) {
    $candidates = @()
    if ($Requested) { $candidates += $Requested }
    $candidates += @(
        $PSScriptRoot,
        (Join-Path $PSScriptRoot '..\build')
    )
    foreach ($c in $candidates) {
        if (-not $c) { continue }
        $full = [IO.Path]::GetFullPath($c)
        if ((Test-Path -LiteralPath (Join-Path $full 'amsmtcfix.dll') -PathType Leaf) -and
            (Test-Path -LiteralPath (Join-Path $full 'amsmtcfix-broker.exe') -PathType Leaf)) {
            return $full
        }
    }
    throw 'Could not locate amsmtcfix.dll and amsmtcfix-broker.exe. Run build.ps1 first or pass -SourceDirectory.'
}

function Stop-RunningAMSMTCFix {
    $ev = $null
    if ([Threading.EventWaitHandle]::TryOpenExisting('Local\AMSMTCFix_Stop', [ref]$ev)) {
        try { [void]$ev.Set() } finally { $ev.Dispose() }
    }
    for ($i = 0; $i -lt 60; $i++) {
        $active = $null
        $stillActive = $false
        if ([Threading.EventWaitHandle]::TryOpenExisting('Local\AMSMTCFix_Active', [ref]$active)) {
            try { $stillActive = $active.WaitOne(0) } finally { $active.Dispose() }
        }
        if (-not $stillActive) { break }
        Start-Sleep -Milliseconds 50
    }
    $sessionId = (Get-Process -Id $PID).SessionId
    $brokers = @(Get-Process -Name 'amsmtcfix-broker' -ErrorAction SilentlyContinue | Where-Object { $_.SessionId -eq $sessionId })
    if ($brokers.Count -gt 0) {
        $brokers | Stop-Process -Force -ErrorAction SilentlyContinue
        $brokers | Wait-Process -Timeout 5 -ErrorAction SilentlyContinue
    }
}

Assert-SessionUser

$install = [IO.Path]::GetFullPath($InstallDirectory)
$expectedInstall = [IO.Path]::GetFullPath((Join-Path $env:LOCALAPPDATA 'AMSMTCFix'))
if ($install -ne $expectedInstall) {
    throw "Refusing unexpected install directory: $install"
}
Assert-NotReparsePoint $install

$pkg = Get-AppxPackage -Name 'AppleInc.AppleMusicWin' -ErrorAction SilentlyContinue
if (-not $pkg) {
    throw 'Apple Music (Microsoft Store / AppleInc.AppleMusicWin) is not installed for the current user.'
}

$source = Resolve-PayloadDirectory $SourceDirectory
$configSource = @(
    (Join-Path $source 'amsmtcfix.ini'),
    (Join-Path $PSScriptRoot '..\config\amsmtcfix.ini')
) | Where-Object { Test-Path -LiteralPath $_ -PathType Leaf } | Select-Object -First 1

Stop-RunningAMSMTCFix

New-Item -ItemType Directory -Path $install -Force | Out-Null
Assert-NotReparsePoint $install

$userSid = [Security.Principal.WindowsIdentity]::GetCurrent().User.Value
& icacls.exe $install /inheritance:r /grant:r `
    "*${userSid}:(OI)(CI)(F)" `
    '*S-1-5-18:(OI)(CI)(F)' `
    '*S-1-15-2-1:(OI)(CI)(RX)' | Out-Null
if ($LASTEXITCODE -ne 0) {
    throw "Failed to apply ACL on $install (icacls exit $LASTEXITCODE)."
}

foreach ($f in @('amsmtcfix.dll', 'amsmtcfix-broker.exe', 'amsmtcfix-ctl.exe')) {
    $srcFile = Join-Path $source $f
    $dstFile = Join-Path $install $f
    if (Test-Path -LiteralPath $srcFile -PathType Leaf) {
        Assert-NotReparsePoint $dstFile
        Copy-Item -LiteralPath $srcFile -Destination $dstFile -Force
    }
}
foreach ($s in @('Uninstall.ps1', 'Uninstall.cmd')) {
    $srcScript = Join-Path $PSScriptRoot $s
    $dstScript = Join-Path $install $s
    if (Test-Path -LiteralPath $srcScript -PathType Leaf) {
        Assert-NotReparsePoint $dstScript
        Copy-Item -LiteralPath $srcScript -Destination $dstScript -Force
    }
}
$iniDest = Join-Path $install 'amsmtcfix.ini'
Assert-NotReparsePoint $iniDest
if ($configSource -and -not (Test-Path -LiteralPath $iniDest -PathType Leaf)) {
    Copy-Item -LiteralPath $configSource -Destination $iniDest -Force
}

# Register AppModel-Runtime/Admin EventID 201 task (user-level, zero login autostart, PID-bound).
$broker = Join-Path $install 'amsmtcfix-broker.exe'
$taskName = "AMSMTCFix-Companion-$userSid"
$service = New-Object -ComObject Schedule.Service
$service.Connect()
$folder = $service.GetFolder('\')
$task = $service.NewTask(0)
$task.RegistrationInfo.Description = 'Start AMSMTCFix automatically when Apple Music launches; exits when Apple Music exits.'
$task.Principal.UserId = $userSid
$task.Principal.LogonType = 3
$task.Principal.RunLevel = 0
$task.Settings.MultipleInstances = 3
$task.Settings.Hidden = $true
$task.Settings.AllowHardTerminate = $true
$task.Settings.DisallowStartIfOnBatteries = $false
$task.Settings.StopIfGoingOnBatteries = $false
$task.Settings.ExecutionTimeLimit = 'PT0S'
$task.Settings.StartWhenAvailable = $false
$task.Settings.AllowDemandStart = $true

$trigger = $task.Triggers.Create(0)
$trigger.Enabled = $true
$trigger.Subscription = @"
<QueryList><Query Id="0" Path="Microsoft-Windows-AppModel-Runtime/Admin"><Select Path="Microsoft-Windows-AppModel-Runtime/Admin">*[System[Provider[@Name='Microsoft-Windows-AppModel-Runtime'] and EventID=201] and EventData[Data[@Name='ImageName']='AppleMusic.exe' and Data[@Name='ApplicationName']='$($pkg.PackageFamilyName)!App']]</Select></Query></QueryList>
"@

$action = $task.Actions.Create(0)
$action.Path = $broker
$action.WorkingDirectory = $install

[void]$folder.RegisterTaskDefinition($taskName, $task, 6, $userSid, $null, 3, $null)
$registered = $folder.GetTask($taskName)
if (-not $registered -or -not $registered.Enabled) {
    throw "Companion scheduled task verification failed: $taskName"
}

# Register per-user Uninstall entry in Windows Settings > Apps.
$uninstallKey = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall\AMSMTCFix'
New-Item -Path $uninstallKey -Force | Out-Null
$uninstallScript = Join-Path $install 'Uninstall.ps1'
$uninstallCmd = "powershell.exe -NoProfile -ExecutionPolicy Bypass -File `"$uninstallScript`""
Set-ItemProperty -Path $uninstallKey -Name DisplayName -Value 'AMSMTCFix (Apple Music SMTC Fix)'
Set-ItemProperty -Path $uninstallKey -Name DisplayVersion -Value '0.1.0'
Set-ItemProperty -Path $uninstallKey -Name Publisher -Value 'AMSMTCFix'
Set-ItemProperty -Path $uninstallKey -Name InstallLocation -Value $install
Set-ItemProperty -Path $uninstallKey -Name DisplayIcon -Value $broker
Set-ItemProperty -Path $uninstallKey -Name UninstallString -Value $uninstallCmd
Set-ItemProperty -Path $uninstallKey -Name QuietUninstallString -Value $uninstallCmd
New-ItemProperty -Path $uninstallKey -Name NoModify -Value 1 -PropertyType DWord -Force | Out-Null
New-ItemProperty -Path $uninstallKey -Name NoRepair -Value 1 -PropertyType DWord -Force | Out-Null

# Attach immediately if Apple Music is already running in this session.
$sessionId = (Get-Process -Id $PID).SessionId
$amRunning = @(Get-Process -Name 'AppleMusic' -ErrorAction SilentlyContinue | Where-Object { $_.SessionId -eq $sessionId })
$attachedNow = $false
if ($amRunning.Count -gt 0) {
    Start-Process -FilePath $broker -WorkingDirectory $install
    for ($i = 0; $i -lt 40; $i++) {
        $active = $null
        if ([Threading.EventWaitHandle]::TryOpenExisting('Local\AMSMTCFix_Active', [ref]$active)) {
            try {
                if ($active.WaitOne(0)) { $attachedNow = $true; break }
            } finally { $active.Dispose() }
        }
        Start-Sleep -Milliseconds 100
    }
}

[pscustomobject]@{
    Installed = $true
    Directory = $install
    AppleMusicPackage = $pkg.PackageFullName
    CompanionTask = $taskName
    AttachedImmediately = $attachedNow
}
