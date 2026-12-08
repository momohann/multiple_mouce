# Installs MultiMouse with the setup, removes it the way Windows does ("Apps &
# features" runs the uninstall command the setup registered) and fails when anything
# is left behind: files, folders, shortcuts, registry entries, the helper service, or
# temporary files. The portable copy's own "Uninstall" is checked the same way.
#
# For a CI machine (an administrator without UAC prompts):
#   pwsh tests/install_uninstall.ps1 -Setup build/bin/MultiMouse-Setup.exe -Portable build/bin/MultiMouse-portable.zip
param(
    [string]$Setup = 'build/bin/MultiMouse-Setup.exe',
    [string]$Portable = 'build/bin/MultiMouse-portable.zip'
)
$ErrorActionPreference = 'Stop'
$Setup = (Resolve-Path $Setup).Path
$Portable = (Resolve-Path $Portable).Path
$uninstallKey = 'Software\Microsoft\Windows\CurrentVersion\Uninstall\MultiMouse'

function Invoke-Program([string]$File, [string[]]$Arguments) {
    $p = Start-Process -FilePath $File -ArgumentList $Arguments -Wait -PassThru
    return $p.ExitCode
}

function Get-Leftovers {
    $found = @()
    $paths = @(
        (Join-Path $env:ProgramFiles 'MultiMouse'),
        (Join-Path $env:LOCALAPPDATA 'Programs\MultiMouse'),
        (Join-Path $env:APPDATA 'MultiMouse'),
        (Join-Path $env:LOCALAPPDATA 'MultiMouse'),
        (Join-Path ([Environment]::GetFolderPath('CommonPrograms')) 'MultiMouse.lnk'),
        (Join-Path ([Environment]::GetFolderPath('Programs')) 'MultiMouse.lnk'),
        (Join-Path ([Environment]::GetFolderPath('CommonPrograms')) 'MultiMouse Help.lnk'),
        (Join-Path ([Environment]::GetFolderPath('Programs')) 'MultiMouse Help.lnk'),
        (Join-Path ([Environment]::GetFolderPath('CommonDesktopDirectory')) 'MultiMouse.lnk'),
        (Join-Path ([Environment]::GetFolderPath('Desktop')) 'MultiMouse.lnk'),
        'HKCU:\Software\MultiMouse',
        "HKLM:\$uninstallKey",
        "HKCU:\$uninstallKey"
    )
    foreach ($p in $paths) {
        if (Test-Path -LiteralPath $p) { $found += $p }
    }
    $run = (Get-ItemProperty 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Run' -ErrorAction SilentlyContinue).MultiMouse
    if ($run) { $found += "autostart entry: $run" }
    if (Get-Service -Name 'MultiMouseSecureDesktop' -ErrorAction SilentlyContinue) { $found += 'service MultiMouseSecureDesktop' }
    Get-ChildItem -LiteralPath $env:TEMP -Filter 'MultiMouse*' -Force -ErrorAction SilentlyContinue |
        ForEach-Object { $found += $_.FullName }
    return $found
}

function Assert-Clean([string]$What) {
    # The temporary copy that did the work exits right after reporting.
    for ($i = 0; $i -lt 20; $i++) {
        $left = @(Get-Leftovers)
        if ($left.Count -eq 0) { break }
        Start-Sleep -Milliseconds 500
    }
    if ($left.Count -ne 0) {
        Get-ChildItem -LiteralPath $env:TEMP -Filter 'MultiMouse-Setup*.log*' -ErrorAction SilentlyContinue |
            ForEach-Object { Write-Host "---- $($_.Name)"; Get-Content -LiteralPath $_.FullName }
        throw "$What left behind:`n  $($left -join "`n  ")"
    }
    $pending = (Get-ItemProperty 'HKLM:\SYSTEM\CurrentControlSet\Control\Session Manager' -ErrorAction SilentlyContinue).PendingFileRenameOperations
    if ($pending -match 'Program Files\\MultiMouse') { throw "$What left files in Program Files for the next restart" }
    Write-Host "${What}: nothing left behind"
}

# What MultiMouse itself creates while it is used: settings, logs, a downloaded update.
function New-UserData {
    New-Item -ItemType Directory -Force -Path (Join-Path $env:APPDATA 'MultiMouse') | Out-Null
    Set-Content -LiteralPath (Join-Path $env:APPDATA 'MultiMouse\config.json') -Value '{}'
    New-Item -ItemType Directory -Force -Path (Join-Path $env:LOCALAPPDATA 'MultiMouse\Updates') | Out-Null
    Set-Content -LiteralPath (Join-Path $env:LOCALAPPDATA 'MultiMouse\multimouse.log') -Value 'log'
    Set-Content -LiteralPath (Join-Path $env:LOCALAPPDATA 'MultiMouse\Updates\MultiMouse-Setup-0.0.1.exe') -Value 'old'
}

function Uninstall-AsWindows([string]$Root) {
    $cmd = (Get-ItemProperty -LiteralPath "${Root}:\$uninstallKey").QuietUninstallString
    if ($cmd -notmatch '^"([^"]+)"\s*(.*)$') { throw "unexpected QuietUninstallString: $cmd" }
    $code = Invoke-Program $Matches[1] ($Matches[2] -split ' ' | Where-Object { $_ })
    if ($code -ne 0) { throw "the uninstall ($Root) exited with $code" }
}

# Earlier steps (the smoke test) may have written logs and a crash-restore record.
foreach ($p in @((Join-Path $env:APPDATA 'MultiMouse'), (Join-Path $env:LOCALAPPDATA 'MultiMouse'), 'HKCU:\Software\MultiMouse')) {
    if (Test-Path -LiteralPath $p) { Remove-Item -LiteralPath $p -Recurse -Force }
}
Get-ChildItem -LiteralPath $env:TEMP -Filter 'MultiMouse*' -Force -ErrorAction SilentlyContinue | Remove-Item -Recurse -Force
Assert-Clean 'the starting point'

# 1. All users, every component (helper service, shortcuts, autostart, cleanup tool).
$code = Invoke-Program $Setup @('--quiet', '--scope=machine', '--features=all', '--components=service,english,cleanup,startmenu,desktop,autostart')
if ($code -ne 0) { throw "the all users installation exited with $code" }
if (-not (Test-Path (Join-Path $env:ProgramFiles 'MultiMouse\MultiMouse.exe'))) { throw 'MultiMouse.exe was not installed' }
if (-not (Get-Service -Name 'MultiMouseSecureDesktop' -ErrorAction SilentlyContinue)) { throw 'the helper service was not installed' }
# The help is built into MultiMouse.exe: the Start menu shortcut opens it, no help files.
$helpLnk = Join-Path ([Environment]::GetFolderPath('CommonPrograms')) 'MultiMouse Help.lnk'
if (-not (Test-Path $helpLnk)) { throw 'the Start menu has no help shortcut' }
$link = (New-Object -ComObject WScript.Shell).CreateShortcut($helpLnk)
if ($link.TargetPath -notlike '*\MultiMouse.exe' -or $link.Arguments -ne '--help-window') {
    throw "the help shortcut opens '$($link.TargetPath) $($link.Arguments)'"
}
if (Test-Path (Join-Path $env:ProgramFiles 'MultiMouse\help')) { throw 'help files were installed' }
New-UserData
Uninstall-AsWindows 'HKLM'
Assert-Clean 'the all users uninstall'

# 2. This user only.
$code = Invoke-Program $Setup @('--quiet', '--scope=user', '--features=all', '--components=english,cleanup,startmenu,desktop,autostart')
if ($code -ne 0) { throw "the per-user installation exited with $code" }
if (-not (Test-Path (Join-Path $env:LOCALAPPDATA 'Programs\MultiMouse\MultiMouse.exe'))) { throw 'MultiMouse.exe was not installed for the user' }
New-UserData
Uninstall-AsWindows 'HKCU'
Assert-Clean 'the per-user uninstall'

# 3. The portable copy removing itself ("Uninstall" in its settings window).
$dir = Join-Path $env:RUNNER_TEMP 'mm-portable'
if (-not $env:RUNNER_TEMP) { $dir = Join-Path ([IO.Path]::GetTempPath()) '..\mm-portable' }
Expand-Archive -LiteralPath $Portable -DestinationPath $dir -Force
New-UserData
$code = Invoke-Program (Join-Path $dir 'MultiMouse\MultiMouse.exe') @('--uninstall', '--quiet', '--remove-settings', '--remove-program')
if ($code -ne 0) { throw "the portable uninstall exited with $code" }
for ($i = 0; $i -lt 20 -and (Test-Path -LiteralPath (Join-Path $dir 'MultiMouse')); $i++) { Start-Sleep -Milliseconds 500 }
if (Test-Path -LiteralPath (Join-Path $dir 'MultiMouse')) {
    throw "the portable copy left: $((Get-ChildItem -Recurse -LiteralPath (Join-Path $dir 'MultiMouse')).FullName -join ', ')"
}
Assert-Clean 'the portable uninstall'
