# Animura Windows Installer

Animura uses Inno Setup to build a per-user Windows installer for the Qt/WebView2
application and its bundled wallpaper modules. The installer is generated as:

```text
installer\output\Animura-Setup-{version}.exe
```

The version comes from the version resource compiled into `Animura.exe`
(`resources\Animura.rc`, currently `1.6.5`). `installer\Animura.iss` reads that
resource when `MyAppVersion` is not supplied, and the build script passes the
detected version explicitly to keep the output filename unambiguous.

## Required Tools

- Windows 10 or 11 (x64).
- CMake 3.30 or newer and the Visual Studio 2022 C++ build tools. The build
  uses `CMakePresets.json` and does not require opening the Visual Studio IDE.
- Qt 6.8.2 for MSVC 2022 x64 at `C:\Qt\6.8.2\msvc2022_64` (or update
  `CMAKE_PREFIX_PATH` in `CMakePresets.json`).
- vcpkg with the WebView2 SDK and minizip-ng static dependencies used by
  `CMakeLists.txt`.
- Node.js and npm for building the React frontend.
- Inno Setup 7. `ISCC.exe` is detected from `-IsccPath`, `ISCC_PATH`,
  `INNO_SETUP_HOME`, `PATH`, the standard Program Files locations, and
  `E:\coding\Inno Setup 7\ISCC.exe`.
- `curl.exe` when the WebView2 bootstrapper is not already cached.

## Build the Installer

From the repository root:

```powershell
powershell.exe -NoProfile -ExecutionPolicy Bypass -File installer\scripts\build-installer.ps1
```

The script:

1. Builds the frontend with `npm run build`.
2. Configures CMake preset `vs2022-x64` when needed and builds the `release`
   preset target `Animura`.
3. Stages only runtime files into `installer\staging`:
   `Animura.exe`, required Qt/WebView2/rendering DLLs, Qt plugin directories,
   `frontend\dist`, and the bundled modules.
4. Validates required DLLs, plugins, frontend files, module manifests, preview
   images, schemas, and default settings. Development artifacts such as
   `AnimuraUnitTests.exe`, `.lib`, `.pdb`, and `.ilk` files are rejected.
5. Uses the cached
   `installer\redist\MicrosoftEdgeWebView2Setup.exe` if present, or downloads
   and verifies Microsoft's official bootstrapper.
6. Locates `ISCC.exe`, compiles `installer\Animura.iss`, verifies the PE output,
   and prints the installer path, size, and SHA-256 hash.

Useful options:

```powershell
# Reuse existing build\Release and frontend\dist output
.\installer\scripts\build-installer.ps1 -SkipBuild -SkipFrontend

# Reuse build\Release but rebuild the frontend
.\installer\scripts\build-installer.ps1 -SkipFrontend

# Use a specific Inno Setup or WebView2 bootstrapper
.\installer\scripts\build-installer.ps1 -IsccPath 'E:\coding\Inno Setup 7\ISCC.exe' `
    -WebView2BootstrapperPath 'C:\downloads\MicrosoftEdgeWebView2Setup.exe'

# Build without bundling the WebView2 bootstrapper
.\installer\scripts\build-installer.ps1 -SkipWebView2Bootstrapper
```

To build the application manually for Release, then stage and compile:

```powershell
Push-Location frontend
npm install
npm run build
Pop-Location

cmake --preset vs2022-x64
cmake --build --preset release --target Animura --parallel

powershell.exe -NoProfile -ExecutionPolicy Bypass `
    -File installer\scripts\build-installer.ps1 -SkipBuild -SkipFrontend
```

After `installer\staging` has been prepared, the script can also be compiled
directly without passing a version:

```powershell
& 'E:\coding\Inno Setup 7\ISCC.exe' 'installer\Animura.iss'
```

This writes `installer\output\Animura-Setup-{version}.exe`, where `{version}`
is read from `installer\staging\Animura.exe`.

## Installer Behavior

- Installs per user to `%LOCALAPPDATA%\Programs\Animura` and requests no
  elevation.
- Creates a Start Menu shortcut and offers an unchecked optional desktop
  shortcut.
- Registers the `.animod` ProgID, Open With entry, capabilities, and shell icon
  by running the installed `Animura.exe --register-file-association`. Registry
  paths and executable arguments are quoted so installation directories with
  spaces work correctly.
- Does not modify the protected Explorer `UserChoice` key. Users choose
  Animura through Open With or Windows default-app settings.
- Installs default module settings only when they do not already exist, so
  upgrades, reinstalls, and uninstallation preserve user settings and
  runtime-installed modules.
- Bundles Microsoft's WebView2 Evergreen Bootstrapper and runs it only when the
  WebView2 Runtime is not already installed. If the runtime is still missing,
  setup displays a warning.
- Uninstalling removes the installed program files and Animura's `.animod`
  registration, while preserving user settings and runtime-installed modules.

## Test Installation

A silent test install can target a separate directory:

```powershell
$setup = (Resolve-Path 'installer\output\Animura-Setup-1.6.5.exe').Path
$dir = Join-Path $env:TEMP 'AnimuraInstallerTest'
$log = Join-Path $env:TEMP 'AnimuraInstallerTest-install.log'

$process = Start-Process -FilePath $setup -ArgumentList @(
    '/VERYSILENT',
    '/SUPPRESSMSGBOXES',
    '/NORESTART',
    ('/DIR="{0}"' -f $dir),
    ('/LOG="{0}"' -f $log)
) -Wait -PassThru
if ($process.ExitCode -ne 0) { throw "Setup failed: $($process.ExitCode)" }
```

Verify the staged runtime and association:

```powershell
(Get-Item "$dir\Animura.exe").VersionInfo
Test-Path "$dir\frontend\dist\index.html"
Test-Path "$dir\modules\ascii-eye\module.json"
Get-Item 'HKCU:\Software\Classes\Animura.ModulePackage\shell\open\command'
```

Launch the installed application, then uninstall it:

```powershell
Start-Process "$dir\Animura.exe"

# Close Animura from its tray icon before uninstalling.
Start-Process "$dir\unins000.exe" -ArgumentList @(
    '/VERYSILENT',
    '/SUPPRESSMSGBOXES',
    '/NORESTART'
) -Wait
```

The uninstaller intentionally leaves user-created modules and existing
`settings.json` files behind, so the test directory may not be completely
removed. Delete it from `%TEMP%` manually after confirming the preserved files.

Installation writes per-user registry entries and a Start Menu shortcut. If a
test must not overwrite an existing installation or association, test on a
clean Windows user profile or VM instead of modifying a working profile.

## Troubleshooting

- **`ISCC.exe` was not found**: Pass `-IsccPath 'E:\coding\Inno Setup 7\ISCC.exe'`
  or add Inno Setup's directory to `PATH`.
- **Staged application is missing Qt DLLs or plugins**: Rebuild Release and
  confirm `windeployqt` is found by CMake and `CMAKE_PREFIX_PATH` points to the
  correct Qt 6.8.2 MSVC 2022 x64 kit.
- **Frontend output is missing**: Run `npm run build` in `frontend\`, or omit
  `-SkipFrontend` so the build script runs it.
- **WebView2 bootstrapper download fails**: Behind a proxy or restricted DNS,
  download the official Microsoft Edge WebView2 Evergreen Bootstrapper and
  place it at `installer\redist\MicrosoftEdgeWebView2Setup.exe`, or pass
  `-WebView2BootstrapperPath`. `-SkipWebView2Bootstrapper` still produces an
  installer, but setup warns if the runtime is absent.
- **Inno Setup cannot find staged files**: Run the build script without
  `-SkipBuild`, or ensure `installer\staging` contains `Animura.exe`, runtime
  DLLs, `frontend\dist`, and `modules` before calling `ISCC.exe` manually.
- **Installed version is unexpected**: Update the version resource in
  `resources\Animura.rc` (and keep `project(Animura VERSION ...)` in
  `CMakeLists.txt` aligned), rebuild Release, and rebuild the installer.
- **Installer output is blocked or flagged by SmartScreen**: The setup
  executable is currently unsigned. Production distribution should sign the
  generated setup executable with a code-signing certificate.
