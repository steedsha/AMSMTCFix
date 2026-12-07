[CmdletBinding()]
param(
    [string]$VcVarsPath = $env:VCVARS64
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $MyInvocation.MyCommand.Path
$build = Join-Path $root 'build'
New-Item -ItemType Directory -Force -Path $build | Out-Null

function Resolve-VcVars([string]$Requested) {
    if ($Requested -and (Test-Path -LiteralPath $Requested -PathType Leaf)) {
        return $Requested
    }
    $vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
    if (Test-Path -LiteralPath $vswhere -PathType Leaf) {
        $vsPath = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
        if ($vsPath) {
            $candidate = Join-Path $vsPath 'VC\Auxiliary\Build\vcvars64.bat'
            if (Test-Path -LiteralPath $candidate -PathType Leaf) { return $candidate }
        }
    }
    foreach ($base in @("${env:ProgramFiles}\Microsoft Visual Studio\2022", "${env:ProgramFiles(x86)}\Microsoft Visual Studio\2022")) {
        foreach ($edition in @('BuildTools', 'Community', 'Professional', 'Enterprise')) {
            $candidate = Join-Path $base "$edition\VC\Auxiliary\Build\vcvars64.bat"
            if (Test-Path -LiteralPath $candidate -PathType Leaf) { return $candidate }
        }
    }
    return $null
}

$vcvars = Resolve-VcVars $VcVarsPath
$hasCl = [bool](Get-Command cl.exe -ErrorAction SilentlyContinue)
if (-not $vcvars -and -not $hasCl) {
    throw 'MSVC x64 environment not found. Run from a Visual Studio x64 Developer Prompt, install VS 2022 C++ Build Tools, or pass -VcVarsPath <path-to-vcvars64.bat>.'
}

$initLine = if ($vcvars) { "call `"$vcvars`" >nul 2>&1`r`nif errorlevel 1 exit /b 1" } else { 'rem using existing MSVC environment' }
$bat = Join-Path $build '_build.cmd'
@"
@echo off
$initLine
cd /d "$build"
cl /nologo /std:c++20 /O2 /W4 /MT /EHsc /guard:cf /utf-8 /LD "$root\src\SmtcFixDll.cpp" /Fe:amsmtcfix.dll runtimeobject.lib ole32.lib user32.lib /link /guard:cf
if errorlevel 1 exit /b 1
cl /nologo /std:c++20 /O2 /W4 /MT /EHsc /guard:cf /utf-8 "$root\src\Broker.cpp" /Fe:amsmtcfix-broker.exe advapi32.lib kernel32.lib /link /guard:cf /SUBSYSTEM:WINDOWS /ENTRY:wmainCRTStartup
if errorlevel 1 exit /b 1
cl /nologo /std:c++20 /O2 /W4 /MT /EHsc /guard:cf /utf-8 "$root\src\CliTool.cpp" /Fe:amsmtcfix-ctl.exe windowsapp.lib ole32.lib /link /guard:cf
if errorlevel 1 exit /b 1
cl /nologo /std:c++20 /O2 /W4 /MT /EHsc /guard:cf /utf-8 "$root\tests\test_logic.cpp" /Fe:test_logic.exe
if errorlevel 1 exit /b 1
test_logic.exe
"@ | Set-Content -LiteralPath $bat -Encoding ascii

cmd /c "`"$bat`""
$code = $LASTEXITCODE
Remove-Item -LiteralPath $bat -Force -ErrorAction SilentlyContinue
if ($code -ne 0) {
    exit $code
}
Copy-Item -LiteralPath (Join-Path $root 'config\amsmtcfix.ini') -Destination (Join-Path $build 'amsmtcfix.ini') -Force
Write-Output "Build & unit tests succeeded in: $build"
