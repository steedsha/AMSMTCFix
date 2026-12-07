[CmdletBinding()]
param(
    [string]$InstallDirectory = (Join-Path $env:LOCALAPPDATA 'AMSMTCFix')
)

$ErrorActionPreference = 'Stop'
[Console]::OutputEncoding = New-Object Text.UTF8Encoding($false)

$install = [IO.Path]::GetFullPath($InstallDirectory)
$expectedInstall = [IO.Path]::GetFullPath((Join-Path $env:LOCALAPPDATA 'AMSMTCFix'))
if ($install -ne $expectedInstall) {
    throw "Refusing unexpected uninstall directory: $install"
}
if (Test-Path -LiteralPath $install) {
    $item = Get-Item -LiteralPath $install -Force
    if (($item.Attributes -band [IO.FileAttributes]::ReparsePoint) -ne 0) {
        throw "Refusing to remove symlink/junction path: $install"
    }
}

# 1. Remove scheduled task FIRST so Apple Music cannot respawn the broker mid-uninstall.
$userSid = [Security.Principal.WindowsIdentity]::GetCurrent().User.Value
$taskName = "AMSMTCFix-Companion-$userSid"
try {
    $service = New-Object -ComObject Schedule.Service
    $service.Connect()
    $folder = $service.GetFolder('\')
    $folder.DeleteTask($taskName, 0)
} catch {
    # Task already removed.
}

# 2. Gracefully unload DLL from any running AppleMusic.exe without killing Apple Music.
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

# 3. Remove HKCU Uninstall registration.
$uninstallKey = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall\AMSMTCFix'
if (Test-Path -LiteralPath $uninstallKey) {
    Remove-Item -LiteralPath $uninstallKey -Recurse -Force
}

# 4. Remove install directory (handle running from inside $install gracefully).
if (Test-Path -LiteralPath $install -PathType Container) {
    Start-Sleep -Milliseconds 250
    try {
        Remove-Item -LiteralPath $install -Recurse -Force -ErrorAction Stop
    } catch {
        Start-Process -FilePath 'cmd.exe' -WindowStyle Hidden -ArgumentList "/c timeout /t 2 /nobreak >nul & rmdir /s /q `"$install`""
    }
}

[pscustomobject]@{
    Uninstalled = $true
    Directory = $install
    CompanionTaskRemoved = $taskName
}
