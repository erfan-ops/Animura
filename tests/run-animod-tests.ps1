<#
.SYNOPSIS
End-to-end tests for Animura .animod file association and package opening.

.DESCRIPTION
Exercises per-user registry registration/unregistration, command-line package
installation (including paths with spaces), single-instance forwarding, error
handling for invalid/missing packages, and legacy .zip package installation.

The script snapshots and restores all registry keys it touches in a finally
block. It does not read or write the protected Explorer UserChoice key.
#>

param(
    [string]$Exe = (Join-Path $PSScriptRoot '..\build\Release\Animura.exe')
)

$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest

$Exe = (Resolve-Path $Exe).Path
$ExeDir = Split-Path -Parent $Exe
$ModulesDir = Join-Path $ExeDir 'modules'
$LogPath = Join-Path $ExeDir 'Animura.log'

$ClassesBase = 'HKCU:\Software\Classes'
$ExtensionKey = Join-Path $ClassesBase '.animod'
$ProgIdKey = Join-Path $ClassesBase 'Animura.ModulePackage'
$ApplicationKey = Join-Path $ClassesBase 'Applications\Animura.exe'
$CapabilitiesRoot = 'HKCU:\Software\Animura'
$RegisteredApplicationsKey = 'HKCU:\Software\RegisteredApplications'

$script:Failures = 0
$script:Passed = 0
$script:TempRoot = Join-Path $env:TEMP ('Animura animod tests ' + [Guid]::NewGuid().ToString('N').Substring(0, 8))
$script:InstalledIds = New-Object System.Collections.Generic.List[string]
$script:BackupDir = Join-Path $script:TempRoot 'registry-backup'
$script:BackupFiles = @{}
$script:RegAppBackupExists = $false
$script:RegAppBackupValue = $null
$script:UserChoicePath = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Explorer\FileExts\.animod\UserChoice'
$script:HadUserChoice = Test-Path $script:UserChoicePath

function Assert-True {
    param([bool]$Condition, [string]$Message)
    if (-not $Condition) {
        throw "ASSERTION FAILED: $Message"
    }
    $script:Passed++
    Write-Host "  [PASS] $Message"
}

function Get-RegistryValue {
    param([string]$Path, [string]$Name = '')
    $subKey = $Path -replace '^HKCU:\\', ''
    $key = [Microsoft.Win32.Registry]::CurrentUser.OpenSubKey($subKey)
    if ($null -eq $key) { return $null }
    try {
        return $key.GetValue($Name, $null, [Microsoft.Win32.RegistryValueOptions]::DoNotExpandEnvironmentNames)
    } finally {
        $key.Dispose()
    }
}

function Test-RegistryValueExists {
    param([string]$Path, [string]$Name = '')
    $subKey = $Path -replace '^HKCU:\\', ''
    $key = [Microsoft.Win32.Registry]::CurrentUser.OpenSubKey($subKey)
    if ($null -eq $key) { return $false }
    try {
        return ($key.GetValueNames() -contains $Name)
    } finally {
        $key.Dispose()
    }
}

function Set-RegistryString {
    param([string]$Path, [string]$Name, [string]$Value)
    if (-not (Test-Path $Path)) { New-Item -Path $Path -Force | Out-Null }
    if ($Name -eq '') {
        Set-Item -Path $Path -Value $Value
    } else {
        New-ItemProperty -Path $Path -Name $Name -Value $Value -PropertyType String -Force | Out-Null
    }
}

function Remove-RegistryTreeIfExists {
    param([string]$Path)
    if (Test-Path $Path) {
        Remove-Item -Path $Path -Recurse -Force
    }
}

function Backup-RegistryState {
    New-Item -ItemType Directory -Force -Path $script:BackupDir | Out-Null
    $paths = @{
        'extension' = 'HKCU\Software\Classes\.animod'
        'progid' = 'HKCU\Software\Classes\Animura.ModulePackage'
        'application' = 'HKCU\Software\Classes\Applications\Animura.exe'
        'animura' = 'HKCU\Software\Animura'
    }
    foreach ($name in $paths.Keys) {
        $psPath = $paths[$name] -replace '^HKCU\\', 'HKCU:\'
        if (Test-Path $psPath) {
            $file = Join-Path $script:BackupDir "$name.reg"
            & reg.exe export $paths[$name] $file /y | Out-Null
            if ($LASTEXITCODE -ne 0) { throw "Failed to export $($paths[$name])" }
            $script:BackupFiles[$name] = $file
        }
    }

    $regAppsSub = 'HKCU\Software\RegisteredApplications'
    $key = [Microsoft.Win32.Registry]::CurrentUser.OpenSubKey('Software\RegisteredApplications')
    if ($null -ne $key) {
        try {
            $names = $key.GetValueNames()
            if ($names -contains 'Animura') {
                $script:RegAppBackupExists = $true
                $script:RegAppBackupValue = [string]$key.GetValue('Animura', '')
            }
        } finally {
            $key.Dispose()
        }
    }
}

function Restore-RegistryState {
    Stop-AllAnimura
    Remove-RegistryTreeIfExists $ExtensionKey
    Remove-RegistryTreeIfExists $ProgIdKey
    Remove-RegistryTreeIfExists $ApplicationKey
    Remove-RegistryTreeIfExists $CapabilitiesRoot

    foreach ($file in $script:BackupFiles.Values) {
        & reg.exe import $file | Out-Null
    }

    if ($script:RegAppBackupExists) {
        Set-ItemProperty -Path $RegisteredApplicationsKey -Name 'Animura' -Value $script:RegAppBackupValue
    } else {
        if (Test-Path $RegisteredApplicationsKey) {
            Remove-ItemProperty -Path $RegisteredApplicationsKey -Name 'Animura' -ErrorAction SilentlyContinue
        }
    }
}

function Stop-AllAnimura {
    Get-Process -Name 'Animura' -ErrorAction SilentlyContinue | ForEach-Object {
        try { Stop-Process -Id $_.Id -Force -ErrorAction SilentlyContinue } catch { }
    }
    Start-Sleep -Milliseconds 250
}

function Quote-Argument {
    param([string]$Value)
    if ($Value -match '[\s"]') {
        return '"' + ($Value -replace '"', '\"') + '"'
    }
    return $Value
}

function Start-AnimuraProcess {
    param([string[]]$Arguments = @())
    $psi = New-Object System.Diagnostics.ProcessStartInfo
    $psi.FileName = $Exe
    $psi.Arguments = (($Arguments | ForEach-Object { Quote-Argument $_ }) -join ' ')
    $psi.UseShellExecute = $false
    return [System.Diagnostics.Process]::Start($psi)
}

function Invoke-AnimuraCli {
    param([string]$Argument)
    $process = Start-AnimuraProcess @($Argument)
    if (-not $process.WaitForExit(10000)) {
        try { $process.Kill() } catch { }
        throw "Animura $Argument timed out"
    }
    return $process.ExitCode
}

function Wait-ForFile {
    param([string]$Path, [int]$TimeoutMs = 10000)
    $deadline = [DateTime]::UtcNow.AddMilliseconds($TimeoutMs)
    while ([DateTime]::UtcNow -lt $deadline) {
        if (Test-Path $Path) { return $true }
        Start-Sleep -Milliseconds 100
    }
    return (Test-Path $Path)
}

function Wait-ForExit {
    param([System.Diagnostics.Process]$Process, [int]$TimeoutMs = 5000)
    if (-not $Process.WaitForExit($TimeoutMs)) {
        return $false
    }
    return $true
}

function New-TestPackage {
    param(
        [string]$Id,
        [string]$FileName,
        [string]$Extension = '.animod'
    )
    $sourceDir = Join-Path $script:TempRoot ("src-" + $Id)
    New-Item -ItemType Directory -Force -Path $sourceDir | Out-Null

    $manifest = @{
        id = $Id
        name = "Test Module $Id"
        description = 'Automated test package'
        version = '1.0.0'
        entry = 'module.dll'
        schema = 'schema.json'
        settings = 'settings.json'
        preview = 'preview.png'
    } | ConvertTo-Json
    $utf8NoBom = New-Object System.Text.UTF8Encoding($false)
    [System.IO.File]::WriteAllText((Join-Path $sourceDir 'module.json'), $manifest, $utf8NoBom)
    [System.IO.File]::WriteAllText((Join-Path $sourceDir 'schema.json'), '{"type":"object","properties":{}}', $utf8NoBom)
    [System.IO.File]::WriteAllText((Join-Path $sourceDir 'settings.json'), '{}', $utf8NoBom)
    [System.IO.File]::WriteAllText((Join-Path $sourceDir 'module.dll'), 'test-module-placeholder', $utf8NoBom)
    Copy-Item -Path (Join-Path $PSScriptRoot '..\resources\animod.ico') -Destination (Join-Path $sourceDir 'preview.png') -Force

    $packageDir = Join-Path $script:TempRoot 'Packages With Spaces'
    New-Item -ItemType Directory -Force -Path $packageDir | Out-Null
    $zipPath = Join-Path $script:TempRoot ($Id + '.zip')
    $packagePath = Join-Path $packageDir ($FileName + $Extension)
    Compress-Archive -Path (Join-Path $sourceDir '*') -DestinationPath $zipPath -Force
    Move-Item -Path $zipPath -Destination $packagePath -Force
    return $packagePath
}

function Assert-PackageInstalled {
    param([string]$Id, [string]$Message)
    $moduleJson = Join-Path $ModulesDir (Join-Path $Id 'module.json')
    $installed = Wait-ForFile $moduleJson 10000
    Assert-True $installed $Message
}

function Test-RegistrationValues {
    $command = '"' + $Exe + '" "%1"'
    $icon = '"' + $Exe + '",-102'

    Assert-True ((Get-RegistryValue $ExtensionKey '') -eq 'Animura.ModulePackage') 'Extension default ProgID is Animura.ModulePackage'
    Assert-True ((Get-RegistryValue $ExtensionKey 'Content Type') -eq 'application/x-animura-module') 'Extension content type is registered'
    Assert-True (Test-RegistryValueExists (Join-Path $ExtensionKey 'OpenWithProgids') 'Animura.ModulePackage') 'OpenWithProgids includes Animura.ModulePackage'
    Assert-True ((Get-RegistryValue $ProgIdKey '') -eq 'Animura Wallpaper Module Package') 'ProgID description is correct'
    Assert-True ((Get-RegistryValue (Join-Path $ProgIdKey 'DefaultIcon') '') -eq $icon) 'ProgID DefaultIcon points at dedicated resource'
    Assert-True ((Get-RegistryValue (Join-Path $ProgIdKey 'shell\open\command') '') -eq $command) 'ProgID open command quotes executable and %1'
    Assert-True ((Get-RegistryValue $ApplicationKey 'FriendlyAppName') -eq 'Animura') 'Applications entry has FriendlyAppName'
    Assert-True (Test-RegistryValueExists (Join-Path $ApplicationKey 'SupportedTypes') '.animod') 'Applications entry supports .animod'
    Assert-True ((Get-RegistryValue (Join-Path $ApplicationKey 'shell\open\command') '') -eq $command) 'Applications open command is correctly quoted'
    Assert-True ((Get-RegistryValue (Join-Path $CapabilitiesRoot 'Capabilities\FileAssociations') '.animod') -eq 'Animura.ModulePackage') 'Capabilities FileAssociations maps .animod'
    Assert-True ((Get-RegistryValue $RegisteredApplicationsKey 'Animura') -eq 'Software\Animura\Capabilities') 'RegisteredApplications exposes Animura capabilities'
}

function Test-IconResource {
    if (-not ('NativeIconProbe' -as [type])) {
        Add-Type @"
using System;
using System.Runtime.InteropServices;
public static class NativeIconProbe {
    [DllImport("shell32.dll", CharSet = CharSet.Unicode)]
    public static extern uint ExtractIconEx(string file, int index, IntPtr[] large, IntPtr[] small, uint count);
}
"@
    }
    $count = [NativeIconProbe]::ExtractIconEx($Exe, -102, $null, $null, 1)
    Assert-True ($count -ge 1) 'Dedicated package icon resource -102 exists in Animura.exe'
}

function Test-RegistryScenario {
    Write-Host "`n[Registry] Registration, Open With, and safe unregistration"
    $exit = Invoke-AnimuraCli '--register-file-association'
    Assert-True ($exit -eq 0) '--register-file-association exits with 0'
    Test-RegistrationValues
    Test-IconResource

    if (-not $script:HadUserChoice) {
        Assert-True (-not (Test-Path $script:UserChoicePath)) 'Protected UserChoice key was not created'
    }

    # Respect an existing third-party legacy association while still adding
    # Animura to Open With.
    Set-RegistryString $ExtensionKey '' 'Other.Animod.Handler'
    New-ItemProperty -Path $ExtensionKey -Name 'CustomUserValue' -Value 'keep-me' -PropertyType String -Force | Out-Null
    $exit = Invoke-AnimuraCli '--register-file-association'
    Assert-True ($exit -eq 0) 'Re-registration preserves an existing third-party default'
    Assert-True ((Get-RegistryValue $ExtensionKey '') -eq 'Other.Animod.Handler') 'Third-party default association was preserved'
    Assert-True ((Get-RegistryValue $ExtensionKey 'CustomUserValue') -eq 'keep-me') 'Custom extension value was preserved'

    $exit = Invoke-AnimuraCli '--unregister-file-association'
    Assert-True ($exit -eq 0) '--unregister-file-association exits with 0'
    Assert-True ((Get-RegistryValue $ExtensionKey '') -eq 'Other.Animod.Handler') 'Unregistration keeps third-party default'
    Assert-True ((Get-RegistryValue $ExtensionKey 'CustomUserValue') -eq 'keep-me') 'Unregistration keeps custom extension value'
    Assert-True (-not (Test-Path $ProgIdKey)) 'Unregistration removes Animura ProgID'
    Assert-True (-not (Test-Path $ApplicationKey)) 'Unregistration removes Applications registration'
    Assert-True (-not (Test-Path (Join-Path $CapabilitiesRoot 'Capabilities'))) 'Unregistration removes capabilities'
    Assert-True ($null -eq (Get-RegistryValue $RegisteredApplicationsKey 'Animura')) 'Unregistration removes RegisteredApplications value'

    # Re-register from a clean extension key, then simulate a user editing the
    # ProgID command. Unregistration must preserve the modified command.
    Remove-RegistryTreeIfExists $ExtensionKey
    $exit = Invoke-AnimuraCli '--register-file-association'
    Assert-True ($exit -eq 0) 'Clean re-registration succeeds'
    Set-RegistryString (Join-Path $ProgIdKey 'shell\open\command') '' '"C:\Other\App.exe" "%1"'
    $exit = Invoke-AnimuraCli '--unregister-file-association'
    Assert-True ($exit -eq 0) 'Unregistration with modified command exits with 0'
    Assert-True ((Get-RegistryValue (Join-Path $ProgIdKey 'shell\open\command') '') -eq '"C:\Other\App.exe" "%1"') 'Modified open command is preserved'
    Assert-True (Test-Path $ProgIdKey) 'ProgID key with user-modified command is preserved'
}

function Test-PackageScenarios {
    Write-Host "`n[Packages] Opening .animod packages with and without a running instance"

    # Auto-registration on first normal launch + clean state for shell tests.
    Stop-AllAnimura
    Remove-RegistryTreeIfExists $ExtensionKey
    Remove-RegistryTreeIfExists $ProgIdKey
    Remove-RegistryTreeIfExists $ApplicationKey

    $primary = Start-AnimuraProcess @('--startup')
    Start-Sleep -Milliseconds 1800
    Assert-True (-not $primary.HasExited) 'Animura starts hidden from --startup'
    Assert-True ((Get-RegistryValue $ExtensionKey '') -eq 'Animura.ModulePackage') 'Normal launch ensures .animod association'

    $forwardId = 'animod-test-forwarded'
    $script:InstalledIds.Add($forwardId)
    $forwardPackage = New-TestPackage -Id $forwardId -FileName 'Forwarded Package With Spaces'
    $second = Start-AnimuraProcess @($forwardPackage)
    Assert-True (Wait-ForExit $second 5000) 'Second instance exits after forwarding package path'
    Assert-PackageInstalled $forwardId 'Running instance installs forwarded .animod package'
    Assert-True (-not $primary.HasExited) 'Primary instance remains running'

    # Corrupted package forwarded to the running instance.
    $badPackage = Join-Path $script:TempRoot 'Packages With Spaces\Corrupted Package.animod'
    [System.IO.File]::WriteAllText($badPackage, 'this is not a zip archive')
    $badProcess = Start-AnimuraProcess @($badPackage)
    Assert-True (Wait-ForExit $badProcess 5000) 'Corrupt package request is forwarded and exits'
    Start-Sleep -Milliseconds 300
    $log = Get-Content -Raw $LogPath -ErrorAction SilentlyContinue
    Assert-True ($log -match 'Module package installation failed') 'Corrupt package produces logged error feedback'
    Assert-True (-not (Test-Path (Join-Path $ModulesDir 'Corrupted Package'))) 'Corrupt package does not create a module directory'

    # Nonexistent path forwarded to the running instance.
    $missingPackage = Join-Path $script:TempRoot 'Packages With Spaces\Does Not Exist.animod'
    $missingProcess = Start-AnimuraProcess @($missingPackage)
    Assert-True (Wait-ForExit $missingProcess 5000) 'Missing package request is forwarded and exits'
    Start-Sleep -Milliseconds 300
    $log = Get-Content -Raw $LogPath -ErrorAction SilentlyContinue
    Assert-True ($log -match 'does not exist or is not accessible') 'Missing package produces a clear logged error'

    Stop-AllAnimura

    # Open via the default shell association (double-click equivalent) when
    # Animura is not running. Skip only if a protected user choice exists that
    # this test must not alter.
    if (-not $script:HadUserChoice) {
        $shellModuleId = 'animod-test-default-shell'
        $script:InstalledIds.Add($shellModuleId)
        $shellPackage = New-TestPackage -Id $shellModuleId -FileName 'Default Double Click Package'
        Start-Process -FilePath $shellPackage | Out-Null
        Assert-PackageInstalled $shellModuleId 'Shell default-open installs .animod when Animura is not running'
        Stop-AllAnimura
    } else {
        Write-Host '  [SKIP] Double-click shell test skipped because a UserChoice already exists'
    }

    # Legacy .zip package still goes through the same pipeline.
    $zipId = 'animod-test-legacy-zip'
    $script:InstalledIds.Add($zipId)
    $zipPackage = New-TestPackage -Id $zipId -FileName 'Legacy Package' -Extension '.zip'
    $zipProcess = Start-AnimuraProcess @($zipPackage)
    Assert-PackageInstalled $zipId 'Existing .zip package installation still works'
    Assert-True (-not $zipProcess.HasExited) 'App stays running after .zip installation'
    Stop-AllAnimura
}

function Cleanup-TestArtifacts {
    Stop-AllAnimura
    foreach ($id in $script:InstalledIds) {
        $dir = Join-Path $ModulesDir $id
        if (Test-Path $dir) {
            Remove-Item -Path $dir -Recurse -Force -ErrorAction SilentlyContinue
        }
    }
    if (Test-Path $script:TempRoot) {
        Remove-Item -Path $script:TempRoot -Recurse -Force -ErrorAction SilentlyContinue
    }
}

Backup-RegistryState
try {
    Test-RegistryScenario
    Test-PackageScenarios
    Write-Host "`nAll $script:Passed integration assertions passed."
}
finally {
    try {
        Restore-RegistryState
    } finally {
        Cleanup-TestArtifacts
    }
}
