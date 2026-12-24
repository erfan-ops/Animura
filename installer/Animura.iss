; Inno Setup installer definition for Animura.
;
; The installer stays per-user (PrivilegesRequired=lowest) so the .animod
; association is written to HKCU\Software\Classes, matching the app's
; per-user registration. The protected Explorer UserChoice key is never
; modified; Windows lets users choose Animura through Open With or Settings.
;
; Build output is expected in ..\build\Release (Qt DLLs, frontend\dist,
; modules, and Animura.exe).

#define MyAppName "Animura"
#define MyAppVersion "1.6.5"
#define MyAppPublisher "Mohammad Erfan Karami"
#define MyAppExeName "Animura.exe"

[Setup]
AppId={{A4E2B6C1-6D77-4F6B-9A31-7C2D5E8F1B90}
AppName={#MyAppName}
AppVersion={#MyAppVersion}
AppPublisher={#MyAppPublisher}
DefaultDirName={localappdata}\Programs\{#MyAppName}
DefaultGroupName={#MyAppName}
DisableProgramGroupPage=yes
PrivilegesRequired=lowest
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
OutputDir=..\dist
OutputBaseFilename=Animura-Setup-{#MyAppVersion}
Compression=lzma2
SolidCompression=yes
WizardStyle=modern
CloseApplications=yes
RestartApplications=no
UninstallDisplayIcon={app}\{#MyAppExeName}

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"; Flags: unchecked

[Files]
Source: "..\build\Release\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs

[Icons]
Name: "{group}\{#MyAppName}"; Filename: "{app}\{#MyAppExeName}"
Name: "{userdesktop}\{#MyAppName}"; Filename: "{app}\{#MyAppExeName}"; Tasks: desktopicon

[Run]
Filename: "{app}\{#MyAppExeName}"; Parameters: "--register-file-association"; Flags: runhidden waituntilterminated; StatusMsg: "Registering .animod file association..."
Filename: "{app}\{#MyAppExeName}"; Description: "{cm:LaunchProgram,{#MyAppName}}"; Flags: nowait postinstall skipifsilent

[UninstallRun]
Filename: "{app}\{#MyAppExeName}"; Parameters: "--unregister-file-association"; Flags: runhidden waituntilterminated; RunOnceId: "UnregisterAnimuraFileAssociation"
