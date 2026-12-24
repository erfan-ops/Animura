<#
.SYNOPSIS
Builds Animura in Release configuration and compiles the Inno Setup installer.

.DESCRIPTION
Steps performed:
  1. Builds the React frontend (unless -SkipFrontend).
  2. Builds the Animura Release target using the CMake presets.
  3. Stages only runtime files into installer\staging.
  4. Validates required DLLs, Qt plugins, frontend assets, and modules.
  5. Caches and bundles the official Microsoft Edge WebView2 bootstrapper.
  6. Locates Inno Setup (ISCC.exe) and compiles installer\Animura.iss.
  7. Verifies the resulting installer and prints its path and size.

.PARAMETER IsccPath
Explicit path to ISCC.exe. If omitted, the script checks ISCC_PATH,
INNO_SETUP_HOME, PATH, and common Inno Setup installations.

.PARAMETER SkipBuild
Skip the frontend and CMake builds and use the existing build\Release output.

.PARAMETER SkipFrontend
Skip rebuilding the React frontend and use the existing frontend\dist output.

.PARAMETER SkipWebView2Bootstrapper
Do not bundle MicrosoftEdgeWebView2Setup.exe. The installer will still
detect a missing WebView2 Runtime and display a warning.

.PARAMETER WebView2BootstrapperPath
Use an existing MicrosoftEdgeWebView2Setup.exe instead of downloading or
using the cached copy in installer\redist.
#>
[CmdletBinding()]
param(
    [string]$IsccPath,
    [switch]$SkipBuild,
    [switch]$SkipFrontend,
    [switch]$SkipWebView2Bootstrapper,
    [string]$WebView2BootstrapperPath
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

# -- Paths --------------------------------------------------------------------

$ScriptDir    = $PSScriptRoot
$InstallerDir = (Resolve-Path -LiteralPath (Join-Path $ScriptDir '..')).Path
$RepoRoot     = (Resolve-Path -LiteralPath (Join-Path $InstallerDir '..')).Path
$BuildDir     = Join-Path $RepoRoot 'build'
$ReleaseDir   = Join-Path $BuildDir 'Release'
$FrontendDir  = Join-Path $RepoRoot 'frontend'
$FrontendDist = Join-Path $FrontendDir 'dist'
$ModulesDir   = Join-Path $RepoRoot 'modules'
$IssPath      = Join-Path $InstallerDir 'Animura.iss'
$StagingDir   = Join-Path $InstallerDir 'staging'
$OutputDir    = Join-Path $InstallerDir 'output'
$RedistDir    = Join-Path $InstallerDir 'redist'

$WebView2BootstrapperName = 'MicrosoftEdgeWebView2Setup.exe'
$WebView2BootstrapperUrl  = 'https://go.microsoft.com/fwlink/p/?LinkId=2124703'

$QtPluginDirs = @(
    'generic',
    'iconengines',
    'imageformats',
    'networkinformation',
    'platforms',
    'styles',
    'tls',
    'translations'
)

$ModuleExcludedExtensions = @('.lib', '.pdb', '.ilk', '.exp', '.log', '.obj', '.tmp')

# -- Helpers ------------------------------------------------------------------

function Write-Step {
    param([string]$Message)
    Write-Host ""
    Write-Host "==> $Message" -ForegroundColor Cyan
}

function Invoke-Native {
    param(
        [string]$FilePath,
        [string[]]$Arguments,
        [string]$WorkingDirectory = $RepoRoot
    )

    Write-Host ("    {0} {1}" -f (Split-Path -Leaf $FilePath), ($Arguments -join ' '))
    Push-Location -LiteralPath $WorkingDirectory
    try {
        & $FilePath @Arguments
        $exitCode = $LASTEXITCODE
    }
    finally {
        Pop-Location
    }

    if ($exitCode -ne 0) {
        throw "Command failed with exit code ${exitCode}: $FilePath $($Arguments -join ' ')"
    }
}

function Reset-Directory {
    param(
        [string]$Path,
        [string]$AllowedRoot
    )

    $full = [System.IO.Path]::GetFullPath($Path)
    $root = [System.IO.Path]::GetFullPath($AllowedRoot).TrimEnd('\') + '\'
    if (-not $full.StartsWith($root, [System.StringComparison]::OrdinalIgnoreCase)) {
        throw "Refusing to modify directory outside $root : $full"
    }
    if (Test-Path -LiteralPath $full) {
        Remove-Item -LiteralPath $full -Recurse -Force
    }
    New-Item -ItemType Directory -Path $full -Force | Out-Null
}

function Copy-DirectoryContents {
    param(
        [string]$Source,
        [string]$Destination,
        [string[]]$ExcludeExtensions = @(),
        [string[]]$ExcludeNames = @()
    )

    $sourceRoot = (Resolve-Path -LiteralPath $Source).Path.TrimEnd('\')
    if (-not (Test-Path -LiteralPath $Destination)) {
        New-Item -ItemType Directory -Path $Destination -Force | Out-Null
    }

    $excludedExtensions = @()
    foreach ($extension in $ExcludeExtensions) {
        $excludedExtensions += $extension.ToLowerInvariant()
    }

    $files = @(Get-ChildItem -LiteralPath $sourceRoot -Recurse -File -Force)
    foreach ($file in $files) {
        if ($ExcludeNames -contains $file.Name) {
            continue
        }
        if ($excludedExtensions -contains $file.Extension.ToLowerInvariant()) {
            continue
        }

        $relative = $file.FullName.Substring($sourceRoot.Length).TrimStart('\')
        $target = Join-Path $Destination $relative
        $targetParent = Split-Path -Parent $target
        if (-not (Test-Path -LiteralPath $targetParent)) {
            New-Item -ItemType Directory -Path $targetParent -Force | Out-Null
        }
        Copy-Item -LiteralPath $file.FullName -Destination $target -Force
    }
}

function Get-PeMachine {
    param([string]$Path)

    if (-not (Test-Path -LiteralPath $Path -PathType Leaf)) {
        return $null
    }

    $stream = [System.IO.File]::Open(
        $Path,
        [System.IO.FileMode]::Open,
        [System.IO.FileAccess]::Read,
        [System.IO.FileShare]::Read
    )
    try {
        $reader = New-Object System.IO.BinaryReader($stream)
        if ($reader.ReadUInt16() -ne 0x5A4D) {
            return $null
        }
        $stream.Position = 0x3C
        $peOffset = $reader.ReadInt32()
        if ($peOffset -le 0 -or ($peOffset + 6) -gt $stream.Length) {
            return $null
        }
        $stream.Position = $peOffset
        if ($reader.ReadUInt32() -ne 0x00004550) {
            return $null
        }
        return [int]$reader.ReadUInt16()
    }
    finally {
        $stream.Dispose()
    }
}

function Get-AppVersion {
    param([string]$ExePath)

    $info = (Get-Item -LiteralPath $ExePath).VersionInfo
    if ($info.FileMajorPart -eq 0 -and $info.FileMinorPart -eq 0 -and $info.FileBuildPart -eq 0) {
        throw "Could not read a valid file version from $ExePath"
    }

    $parts = @($info.FileMajorPart, $info.FileMinorPart, $info.FileBuildPart)
    if ($info.FilePrivatePart -gt 0) {
        $parts += $info.FilePrivatePart
    }
    return ($parts -join '.')
}

function Get-ModuleManifest {
    param([string]$ModuleDir)

    $manifestPath = Join-Path $ModuleDir 'module.json'
    if (-not (Test-Path -LiteralPath $manifestPath -PathType Leaf)) {
        throw "module.json is missing in module directory: $ModuleDir"
    }

    try {
        $manifest = Get-Content -LiteralPath $manifestPath -Raw | ConvertFrom-Json
    }
    catch {
        throw "Invalid JSON in ${manifestPath}: $($_.Exception.Message)"
    }

    $requiredFields = @('id', 'name', 'version', 'entry', 'schema', 'settings', 'preview')
    foreach ($field in $requiredFields) {
        if (-not ($manifest.PSObject.Properties.Name -contains $field)) {
            throw "module.json in $ModuleDir is missing required field '$field'"
        }
    }

    $id = [string]$manifest.id
    if ([string]::IsNullOrWhiteSpace($id) -or $id -match '[\\/:*?"<>|]') {
        throw "Invalid module id '$id' in $ModuleDir"
    }

    $moduleRoot = [System.IO.Path]::GetFullPath($ModuleDir).TrimEnd('\') + '\'
    foreach ($field in @('entry', 'schema', 'settings', 'preview')) {
        $relative = [string]$manifest.PSObject.Properties[$field].Value
        if ([string]::IsNullOrWhiteSpace($relative)) {
            throw "Module '$id' has an empty '$field' field in $manifestPath"
        }
        $fullPath = [System.IO.Path]::GetFullPath((Join-Path $ModuleDir $relative))
        if (-not $fullPath.StartsWith($moduleRoot, [System.StringComparison]::OrdinalIgnoreCase)) {
            throw "Module '$id' field '$field' escapes its directory: $relative"
        }
        if (-not (Test-Path -LiteralPath $fullPath -PathType Leaf)) {
            throw "Module '$id' references missing '$field' file: $relative"
        }
    }

    foreach ($jsonField in @('schema', 'settings')) {
        $relative = [string]$manifest.PSObject.Properties[$jsonField].Value
        $jsonPath = Join-Path $ModuleDir $relative
        try {
            Get-Content -LiteralPath $jsonPath -Raw | ConvertFrom-Json | Out-Null
        }
        catch {
            throw "Invalid JSON in ${jsonPath}: $($_.Exception.Message)"
        }
    }

    return $manifest
}

function Copy-ModulesToStage {
    param(
        [string]$SourceModules,
        [string]$Stage,
        [string[]]$ExcludedExtensions
    )

    $stageModules = Join-Path $Stage 'modules'
    $stageSettings = Join-Path $Stage 'module-settings'
    New-Item -ItemType Directory -Path $stageModules -Force | Out-Null
    New-Item -ItemType Directory -Path $stageSettings -Force | Out-Null

    $moduleDirs = @(
        Get-ChildItem -LiteralPath $SourceModules -Directory |
            Where-Object { $_.Name -notlike 'animod-test-*' } |
            Sort-Object Name
    )
    if ($moduleDirs.Count -eq 0) {
        throw "No module directories found under $SourceModules"
    }

    foreach ($dir in $moduleDirs) {
        $manifest = Get-ModuleManifest -ModuleDir $dir.FullName

        $stagedModuleDir = Join-Path $stageModules $dir.Name
        Copy-DirectoryContents -Source $dir.FullName -Destination $stagedModuleDir -ExcludeExtensions $ExcludedExtensions

        $settingsRelative = [string]$manifest.PSObject.Properties['settings'].Value
        $settingsSource = Join-Path $dir.FullName $settingsRelative
        $settingsDestDir = Join-Path $stageSettings $dir.Name
        New-Item -ItemType Directory -Path $settingsDestDir -Force | Out-Null
        $settingsDest = Join-Path $settingsDestDir $settingsRelative
        $settingsDestParent = Split-Path -Parent $settingsDest
        if (-not (Test-Path -LiteralPath $settingsDestParent)) {
            New-Item -ItemType Directory -Path $settingsDestParent -Force | Out-Null
        }
        Copy-Item -LiteralPath $settingsSource -Destination $settingsDest -Force
    }

    Write-Host ("    Staged {0} modules" -f $moduleDirs.Count)
}

function Test-StagedApplication {
    param(
        [string]$Stage,
        [string]$ExeName
    )

    $requiredFiles = @(
        (Join-Path $Stage $ExeName),
        (Join-Path $Stage 'Qt6Core.dll'),
        (Join-Path $Stage 'Qt6Gui.dll'),
        (Join-Path $Stage 'Qt6Network.dll'),
        (Join-Path $Stage 'Qt6Svg.dll'),
        (Join-Path $Stage 'Qt6Widgets.dll'),
        (Join-Path $Stage 'WebView2Loader.dll'),
        (Join-Path $Stage 'iconengines\qsvgicon.dll'),
        (Join-Path $Stage 'imageformats\qjpeg.dll'),
        (Join-Path $Stage 'platforms\qwindows.dll'),
        (Join-Path $Stage 'styles\qmodernwindowsstyle.dll'),
        (Join-Path $Stage 'tls\qschannelbackend.dll'),
        (Join-Path $Stage 'frontend\dist\index.html')
    )

    foreach ($file in $requiredFiles) {
        if (-not (Test-Path -LiteralPath $file -PathType Leaf)) {
            throw "Staged application is missing required file: $file"
        }
    }

    $modulesDir = Join-Path $Stage 'modules'
    $moduleDirs = @(Get-ChildItem -LiteralPath $modulesDir -Directory -ErrorAction SilentlyContinue)
    if ($moduleDirs.Count -eq 0) {
        throw "Staged application contains no modules under $modulesDir"
    }

    $settingsRoot = Join-Path $Stage 'module-settings'
    foreach ($dir in $moduleDirs) {
        $manifest = Get-ModuleManifest -ModuleDir $dir.FullName
        $settingsRelative = [string]$manifest.PSObject.Properties['settings'].Value
        $settingsDefault = Join-Path (Join-Path $settingsRoot $dir.Name) $settingsRelative
        if (-not (Test-Path -LiteralPath $settingsDefault -PathType Leaf)) {
            throw "Missing staged default settings for module '$($dir.Name)': $settingsDefault"
        }
    }

    $forbidden = @(
        Get-ChildItem -LiteralPath $Stage -Recurse -File -Force |
            Where-Object {
                $_.Extension -in @('.lib', '.pdb', '.ilk', '.exp', '.obj') -or
                $_.Name -eq 'AnimuraUnitTests.exe'
            }
    )
    if ($forbidden.Count -gt 0) {
        $sample = ($forbidden | Select-Object -First 5 | ForEach-Object { $_.FullName }) -join ', '
        throw "Staging contains development artifacts: $sample"
    }

    Write-Host ("    Validated {0} modules and {1} required runtime files" -f $moduleDirs.Count, $requiredFiles.Count)
}

function Find-Iscc {
    param([string]$Override)

    $candidates = New-Object System.Collections.Generic.List[string]
    if ($Override) { $candidates.Add($Override) }
    if ($env:ISCC_PATH) { $candidates.Add($env:ISCC_PATH) }
    if ($env:INNO_SETUP_HOME) { $candidates.Add((Join-Path $env:INNO_SETUP_HOME 'ISCC.exe')) }

    $command = Get-Command 'ISCC.exe' -ErrorAction SilentlyContinue
    if ($command) { $candidates.Add($command.Source) }

    $candidates.Add('E:\coding\Inno Setup 7\ISCC.exe')

    if (${env:ProgramFiles(x86)}) {
        $candidates.Add((Join-Path ${env:ProgramFiles(x86)} 'Inno Setup 7\ISCC.exe'))
        $candidates.Add((Join-Path ${env:ProgramFiles(x86)} 'Inno Setup 6\ISCC.exe'))
    }
    if ($env:ProgramFiles) {
        $candidates.Add((Join-Path $env:ProgramFiles 'Inno Setup 7\ISCC.exe'))
        $candidates.Add((Join-Path $env:ProgramFiles 'Inno Setup 6\ISCC.exe'))
    }

    foreach ($candidate in $candidates) {
        if ($candidate -and (Test-Path -LiteralPath $candidate -PathType Leaf)) {
            return (Resolve-Path -LiteralPath $candidate).Path
        }
    }

    throw "Inno Setup compiler (ISCC.exe) was not found. Install Inno Setup 7 or pass -IsccPath '<path to ISCC.exe>'."
}

function Assert-OfficialMicrosoftBootstrapper {
    param([string]$Path)

    if (-not (Test-Path -LiteralPath $Path -PathType Leaf)) {
        throw "WebView2 bootstrapper not found: $Path"
    }

    $file = Get-Item -LiteralPath $Path
    if ($file.Length -lt 500KB) {
        throw "WebView2 bootstrapper is unexpectedly small ($($file.Length) bytes): $Path"
    }

    $signature = Get-AuthenticodeSignature -FilePath $Path
    if ($signature.Status -ne 'Valid') {
        throw "WebView2 bootstrapper signature is not valid ($($signature.Status)): $Path"
    }
    if ($null -eq $signature.SignerCertificate -or $signature.SignerCertificate.Subject -notmatch 'Microsoft Corporation') {
        throw "WebView2 bootstrapper is not signed by Microsoft Corporation: $Path"
    }
}

function Resolve-WebView2Bootstrapper {
    param(
        [string]$ExplicitPath,
        [switch]$Skip
    )

    if ($Skip) {
        return $null
    }

    if ($ExplicitPath) {
        $resolved = (Resolve-Path -LiteralPath $ExplicitPath).Path
        Assert-OfficialMicrosoftBootstrapper -Path $resolved
        return $resolved
    }

    $cachePath = Join-Path $RedistDir $WebView2BootstrapperName
    if (Test-Path -LiteralPath $cachePath -PathType Leaf) {
        Assert-OfficialMicrosoftBootstrapper -Path $cachePath
        return $cachePath
    }

    Write-Host "    WebView2 bootstrapper not cached; downloading from Microsoft..."
    if (-not (Test-Path -LiteralPath $RedistDir)) {
        New-Item -ItemType Directory -Path $RedistDir -Force | Out-Null
    }

    $tempFile = Join-Path $env:TEMP ("MicrosoftEdgeWebView2Setup-" + [Guid]::NewGuid().ToString('N') + ".exe")
    try {
        $curl = Get-Command 'curl.exe' -ErrorAction SilentlyContinue
        if ($curl) {
            & $curl.Source '-L' '--fail' '--silent' '--show-error' '--max-time' '120' '-o' $tempFile $WebView2BootstrapperUrl
            if ($LASTEXITCODE -ne 0) {
                throw "curl.exe failed with exit code $LASTEXITCODE while downloading $WebView2BootstrapperUrl"
            }
        }
        else {
            [Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12
            Invoke-WebRequest -Uri $WebView2BootstrapperUrl -OutFile $tempFile -UseBasicParsing -MaximumRedirection 5
        }

        Assert-OfficialMicrosoftBootstrapper -Path $tempFile
        Move-Item -LiteralPath $tempFile -Destination $cachePath -Force
    }
    catch {
        if (Test-Path -LiteralPath $tempFile) {
            Remove-Item -LiteralPath $tempFile -Force -ErrorAction SilentlyContinue
        }
        throw ("Could not obtain the official Microsoft Edge WebView2 bootstrapper: " +
            $_.Exception.Message + "`n" +
            "Place $WebView2BootstrapperName in '$RedistDir' manually, pass -WebView2BootstrapperPath, " +
            "or rerun with -SkipWebView2Bootstrapper (the installer will then warn on systems without the runtime).")
    }

    return $cachePath
}

function Find-Npm {
    foreach ($name in @('npm.cmd', 'npm.exe', 'npm')) {
        $command = Get-Command $name -ErrorAction SilentlyContinue
        if ($command) {
            return $command.Source
        }
    }
    return $null
}

function Find-Cmake {
    foreach ($name in @('cmake.exe', 'cmake')) {
        $command = Get-Command $name -ErrorAction SilentlyContinue
        if ($command) {
            return $command.Source
        }
    }
    return $null
}

# -- Main ---------------------------------------------------------------------

function Invoke-Main {
    Write-Host "Animura Installer Build" -ForegroundColor Cyan
    Write-Host "  Repository: $RepoRoot"
    Write-Host "  Installer:  $InstallerDir"
    Write-Host "  Staging:    $StagingDir"
    Write-Host "  Output:     $OutputDir"

    if (-not $SkipBuild) {
        if (-not $SkipFrontend) {
            Write-Step "Building React frontend"
            $npm = Find-Npm
            if (-not $npm) {
                throw "npm was not found on PATH. Install Node.js or rerun with -SkipFrontend using an existing frontend\dist."
            }
            if (-not (Test-Path -LiteralPath (Join-Path $FrontendDir 'node_modules'))) {
                Invoke-Native -FilePath $npm -Arguments @('install') -WorkingDirectory $FrontendDir
            }
            Invoke-Native -FilePath $npm -Arguments @('run', 'build') -WorkingDirectory $FrontendDir
        }
        else {
            Write-Step "Skipping React frontend build (-SkipFrontend)"
        }

        if (-not (Test-Path -LiteralPath (Join-Path $FrontendDist 'index.html') -PathType Leaf)) {
            throw "Frontend build output is missing: $(Join-Path $FrontendDist 'index.html')"
        }

        Write-Step "Building Animura Release configuration"
        $cmake = Find-Cmake
        if (-not $cmake) {
            throw "cmake was not found on PATH."
        }
        if (-not (Test-Path -LiteralPath (Join-Path $BuildDir 'CMakeCache.txt') -PathType Leaf)) {
            Invoke-Native -FilePath $cmake -Arguments @('--preset', 'vs2022-x64') -WorkingDirectory $RepoRoot
        }
        Invoke-Native -FilePath $cmake -Arguments @('--build', '--preset', 'release', '--target', 'Animura', '--parallel') -WorkingDirectory $RepoRoot
    }
    else {
        Write-Step "Skipping application build (-SkipBuild)"
    }

    $exeSource = Join-Path $ReleaseDir 'Animura.exe'
    if (-not (Test-Path -LiteralPath $exeSource -PathType Leaf)) {
        throw "Animura.exe was not found at $exeSource. Build the Release configuration first."
    }

    Write-Step "Preparing staging directory"
    Reset-Directory -Path $StagingDir -AllowedRoot $InstallerDir
    Copy-Item -LiteralPath $exeSource -Destination (Join-Path $StagingDir 'Animura.exe') -Force

    Write-Step "Staging Qt runtime and WebView2 loader"
    $runtimeDlls = @(Get-ChildItem -LiteralPath $ReleaseDir -File -Filter '*.dll')
    if ($runtimeDlls.Count -eq 0) {
        throw "No runtime DLLs were found in $ReleaseDir. Rebuild Release so windeployqt can deploy them."
    }
    foreach ($dll in $runtimeDlls) {
        Copy-Item -LiteralPath $dll.FullName -Destination (Join-Path $StagingDir $dll.Name) -Force
    }
    foreach ($pluginDir in $QtPluginDirs) {
        $pluginSource = Join-Path $ReleaseDir $pluginDir
        if (Test-Path -LiteralPath $pluginSource -PathType Container) {
            Copy-DirectoryContents -Source $pluginSource -Destination (Join-Path $StagingDir $pluginDir)
        }
    }
    Write-Host ("    Staged {0} runtime DLLs" -f $runtimeDlls.Count)

    Write-Step "Staging React frontend"
    $frontendSource = $FrontendDist
    if (-not (Test-Path -LiteralPath (Join-Path $frontendSource 'index.html') -PathType Leaf)) {
        $fallback = Join-Path $ReleaseDir 'frontend\dist'
        if (Test-Path -LiteralPath (Join-Path $fallback 'index.html') -PathType Leaf) {
            $frontendSource = $fallback
        }
        else {
            throw "Frontend build output is missing. Run 'npm run build' in frontend\ or omit -SkipBuild."
        }
    }
    Copy-DirectoryContents -Source $frontendSource -Destination (Join-Path $StagingDir 'frontend\dist')

    Write-Step "Staging bundled wallpaper modules"
    Copy-ModulesToStage -SourceModules $ModulesDir -Stage $StagingDir -ExcludedExtensions $ModuleExcludedExtensions

    Write-Step "Staging WebView2 bootstrapper"
    $bootstrapper = Resolve-WebView2Bootstrapper -ExplicitPath $WebView2BootstrapperPath -Skip:$SkipWebView2Bootstrapper
    if ($bootstrapper) {
        $bootstrapperDir = Join-Path $StagingDir 'redist'
        New-Item -ItemType Directory -Path $bootstrapperDir -Force | Out-Null
        Copy-Item -LiteralPath $bootstrapper -Destination (Join-Path $bootstrapperDir $WebView2BootstrapperName) -Force
        Write-Host "    Bootstrapper: $bootstrapper"
    }
    else {
        Write-Host "    WebView2 bootstrapper skipped; installer will warn if the runtime is missing." -ForegroundColor Yellow
    }

    Write-Step "Validating staged application"
    Test-StagedApplication -Stage $StagingDir -ExeName 'Animura.exe'

    $machine = Get-PeMachine -Path (Join-Path $StagingDir 'Animura.exe')
    if ($machine -ne 0x8664) {
        throw ("Staged Animura.exe is not an x64 PE executable (machine 0x{0:X4})." -f [int]$machine)
    }

    $version = Get-AppVersion -ExePath (Join-Path $StagingDir 'Animura.exe')
    $stagedFiles = @(Get-ChildItem -LiteralPath $StagingDir -Recurse -File -Force)
    $stagedBytes = ($stagedFiles | Measure-Object -Property Length -Sum).Sum
    Write-Host ("    Version: {0}; Files: {1}; Size: {2:N1} MB" -f $version, $stagedFiles.Count, ($stagedBytes / 1MB))

    Write-Step "Locating Inno Setup compiler"
    $iscc = Find-Iscc -Override $IsccPath
    Write-Host "    ISCC: $iscc"
    & $iscc '--version'

    Write-Step "Compiling installer"
    if (-not (Test-Path -LiteralPath $OutputDir)) {
        New-Item -ItemType Directory -Path $OutputDir -Force | Out-Null
    }
    $outputFile = Join-Path $OutputDir "Animura-Setup-$version.exe"
    if (Test-Path -LiteralPath $outputFile) {
        Remove-Item -LiteralPath $outputFile -Force
    }

    Invoke-Native -FilePath $iscc -Arguments @(
        "--define=MyAppVersion=$version",
        "--output-dir=$OutputDir",
        $IssPath
    ) -WorkingDirectory $InstallerDir

    Write-Step "Verifying installer output"
    if (-not (Test-Path -LiteralPath $outputFile -PathType Leaf)) {
        throw "Installer output was not created: $outputFile"
    }
    $installerFile = Get-Item -LiteralPath $outputFile
    if ($installerFile.Length -le 0) {
        throw "Installer output is empty: $outputFile"
    }
    if ($null -eq (Get-PeMachine -Path $outputFile)) {
        throw "Installer output is not a valid PE executable: $outputFile"
    }
    $hash = (Get-FileHash -LiteralPath $outputFile -Algorithm SHA256).Hash

    Write-Host ""
    Write-Host "Installer built successfully." -ForegroundColor Green
    Write-Host "  Path:   $($installerFile.FullName)"
    Write-Host "  Size:   $($installerFile.Length) bytes ($([Math]::Round($installerFile.Length / 1MB, 2)) MB)"
    Write-Host "  SHA256: $hash"
}

try {
    Invoke-Main
}
catch {
    Write-Host ""
    Write-Host "BUILD FAILED: $($_.Exception.Message)" -ForegroundColor Red
    exit 1
}
