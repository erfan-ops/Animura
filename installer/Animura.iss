; Inno Setup installer definition for Animura.
;
; Per-user install (PrivilegesRequired=lowest) so the .animod association is
; written to HKCU\Software\Classes, matching the app's per-user registration.
; The protected Explorer UserChoice key is never modified; users choose
; Animura through Open With or Settings -> Default apps.
;
; Build with installer\scripts\build-installer.ps1. It builds Animura in
; Release configuration, prepares installer\staging with only runtime files,
; validates them, and invokes Inno Setup's ISCC.exe.
;
; For a manual compile, run the build script with -SkipBuild first (or stage
; the app yourself), then run:
;   ISCC.exe installer\Animura.iss
; The version is read from the built Animura.exe version resource
; (resources\Animura.rc is the source of truth). The build script also passes
; /DMyAppVersion=<version> to avoid ambiguity.

#define MyAppName "Animura"
#define MyAppPublisher "Mohammad Erfan Karami"
#define MyAppExeName "Animura.exe"
#define StagingDir AddBackslash(SourcePath) + "staging"
#define WebView2BootstrapperName "MicrosoftEdgeWebView2Setup.exe"
#define WebView2BootstrapperPath StagingDir + "\redist\" + WebView2BootstrapperName

#ifndef MyAppVersion
  #define MyAppVersion RemoveFileExt(GetVersionNumbersString(StagingDir + "\" + MyAppExeName))
#endif

#if FileExists(WebView2BootstrapperPath)
  #define IncludeWebView2Bootstrapper
#endif

[Setup]
AppId={{A4E2B6C1-6D77-4F6B-9A31-7C2D5E8F1B90}
AppName={#MyAppName}
AppVersion={#MyAppVersion}
AppVerName={#MyAppName} {#MyAppVersion}
AppPublisher={#MyAppPublisher}
DefaultDirName={localappdata}\Programs\{#MyAppName}
DefaultGroupName={#MyAppName}
DisableProgramGroupPage=yes
PrivilegesRequired=lowest
MinVersion=10.0
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
OutputDir=output
OutputBaseFilename=Animura-Setup-{#MyAppVersion}
SetupIconFile=..\resources\icon.ico
Compression=lzma2
SolidCompression=yes
WizardStyle=modern
CloseApplications=yes
RestartApplications=no
UninstallDisplayIcon={app}\{#MyAppExeName}
VersionInfoVersion={#MyAppVersion}
VersionInfoProductName={#MyAppName}
VersionInfoProductVersion={#MyAppVersion}
VersionInfoDescription={#MyAppName} Setup
VersionInfoCompany={#MyAppPublisher}
VersionInfoCopyright=Copyright (C) 2026 {#MyAppPublisher}

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"; Flags: unchecked

[Files]
; Executable and Qt / WebView2 loader runtime DLLs from the staged deployment.
Source: "{#StagingDir}\{#MyAppExeName}"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#StagingDir}\*.dll"; DestDir: "{app}"; Flags: ignoreversion

; Qt plugin directories deployed by windeployqt.
#if DirExists(StagingDir + "\generic")
Source: "{#StagingDir}\generic\*"; DestDir: "{app}\generic"; Flags: ignoreversion recursesubdirs createallsubdirs
#endif
#if DirExists(StagingDir + "\iconengines")
Source: "{#StagingDir}\iconengines\*"; DestDir: "{app}\iconengines"; Flags: ignoreversion recursesubdirs createallsubdirs
#endif
#if DirExists(StagingDir + "\imageformats")
Source: "{#StagingDir}\imageformats\*"; DestDir: "{app}\imageformats"; Flags: ignoreversion recursesubdirs createallsubdirs
#endif
#if DirExists(StagingDir + "\networkinformation")
Source: "{#StagingDir}\networkinformation\*"; DestDir: "{app}\networkinformation"; Flags: ignoreversion recursesubdirs createallsubdirs
#endif
#if DirExists(StagingDir + "\platforms")
Source: "{#StagingDir}\platforms\*"; DestDir: "{app}\platforms"; Flags: ignoreversion recursesubdirs createallsubdirs
#endif
#if DirExists(StagingDir + "\styles")
Source: "{#StagingDir}\styles\*"; DestDir: "{app}\styles"; Flags: ignoreversion recursesubdirs createallsubdirs
#endif
#if DirExists(StagingDir + "\tls")
Source: "{#StagingDir}\tls\*"; DestDir: "{app}\tls"; Flags: ignoreversion recursesubdirs createallsubdirs
#endif
#if DirExists(StagingDir + "\translations")
Source: "{#StagingDir}\translations\*"; DestDir: "{app}\translations"; Flags: ignoreversion recursesubdirs createallsubdirs
#endif

; React frontend (loaded by WebView2 from frontend\dist relative to the exe).
Source: "{#StagingDir}\frontend\dist\*"; DestDir: "{app}\frontend\dist"; Flags: ignoreversion recursesubdirs createallsubdirs

; Bundled wallpaper modules. Non-settings files are updated on upgrade.
Source: "{#StagingDir}\modules\*"; DestDir: "{app}\modules"; Excludes: "settings.json,*.lib,*.pdb,*.ilk,*.exp,*.log"; Flags: ignoreversion recursesubdirs createallsubdirs

; Default module settings: install only when absent, never overwrite or remove
; user settings during upgrades/uninstalls. This also preserves runtime-installed
; modules because the installer never deletes unlisted files under modules\.
Source: "{#StagingDir}\module-settings\*"; DestDir: "{app}\modules"; Flags: onlyifdoesntexist uninsneveruninstall recursesubdirs createallsubdirs

; Optional official WebView2 Evergreen Bootstrapper. Extracted only if the
; runtime is not already installed.
#ifdef IncludeWebView2Bootstrapper
Source: "{#WebView2BootstrapperPath}"; DestDir: "{tmp}"; Flags: deleteafterinstall; Check: not WebView2RuntimeInstalled
#endif

[Icons]
Name: "{group}\{#MyAppName}"; Filename: "{app}\{#MyAppExeName}"
Name: "{userdesktop}\{#MyAppName}"; Filename: "{app}\{#MyAppExeName}"; Tasks: desktopicon

[Run]
#ifdef IncludeWebView2Bootstrapper
Filename: "{tmp}\{#WebView2BootstrapperName}"; Parameters: "/silent /install"; StatusMsg: "Installing Microsoft Edge WebView2 Runtime..."; Flags: runhidden waituntilterminated; Check: not WebView2RuntimeInstalled
#endif
Filename: "{app}\{#MyAppExeName}"; Parameters: "--register-file-association"; Flags: runhidden waituntilterminated; StatusMsg: "Registering .animod file association..."
Filename: "{app}\{#MyAppExeName}"; Description: "{cm:LaunchProgram,{#MyAppName}}"; Flags: nowait postinstall skipifsilent

[UninstallRun]
Filename: "{app}\{#MyAppExeName}"; Parameters: "--unregister-file-association"; Flags: runhidden waituntilterminated; RunOnceId: "UnregisterAnimuraFileAssociation"

[Code]
function WebView2RuntimeInstalled: Boolean;
var
  Version: String;
begin
  Result :=
    (RegQueryStringValue(HKEY_LOCAL_MACHINE, 'SOFTWARE\WOW6432Node\Microsoft\EdgeUpdate\Clients\{F3017226-FE2A-4295-8BDF-00C3A9A7E4C5}', 'pv', Version) and (Version <> '') and (Version <> '0.0.0.0')) or
    (RegQueryStringValue(HKEY_LOCAL_MACHINE, 'SOFTWARE\Microsoft\EdgeUpdate\Clients\{F3017226-FE2A-4295-8BDF-00C3A9A7E4C5}', 'pv', Version) and (Version <> '') and (Version <> '0.0.0.0')) or
    (RegQueryStringValue(HKEY_CURRENT_USER, 'Software\Microsoft\EdgeUpdate\Clients\{F3017226-FE2A-4295-8BDF-00C3A9A7E4C5}', 'pv', Version) and (Version <> '') and (Version <> '0.0.0.0'));
end;

procedure CurStepChanged(CurStep: TSetupStep);
begin
  if (CurStep = ssDone) and (not WebView2RuntimeInstalled) then
    SuppressibleMsgBox(
      'Animura requires the Microsoft Edge WebView2 Runtime, which was not detected.' + #13#10 +
      'Install it from the Microsoft WebView2 download page and then start Animura.',
      mbInformation, MB_OK, IDOK);
end;
