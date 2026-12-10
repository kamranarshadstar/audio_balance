; Inno Setup 6 script for VocalRider.  Build with build.ps1 (or: iscc installer\VocalRider.iss after
; publishing the app into ..\dist).  The app is self-contained .NET 8 and the engine links the C/C++
; runtime statically, so no separate runtime installers are needed.

#define AppName "VocalRider"
#define AppVersion "1.0.0"
#define AppPublisher "VocalRider"
#define AppExe "VocalRider.exe"

[Setup]
AppId={{6B0C3E52-8C7B-4D6B-9E1A-5C2F7B3D9A41}
AppName={#AppName}
AppVersion={#AppVersion}
AppVerName={#AppName} {#AppVersion}
AppPublisher={#AppPublisher}
DefaultDirName={autopf}\{#AppName}
DefaultGroupName={#AppName}
DisableProgramGroupPage=yes
OutputDir=Output
OutputBaseFilename=VocalRider-Setup-{#AppVersion}
SetupIconFile=..\app\VocalRider\Assets\VocalRider.ico
UninstallDisplayIcon={app}\{#AppExe}
Compression=lzma2/max
SolidCompression=yes
WizardStyle=modern
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0.17763
PrivilegesRequiredOverridesAllowed=dialog
CloseApplications=yes
RestartApplications=no

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"
Name: "autostart"; Description: "Start VocalRider in the system tray when I sign in"; GroupDescription: "Startup:"; Flags: unchecked

[Files]
Source: "..\dist\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "..\README.md"; DestDir: "{app}"; DestName: "README.txt"; Flags: ignoreversion isreadme
Source: "..\docs\*"; DestDir: "{app}\docs"; Flags: ignoreversion

[Icons]
Name: "{group}\{#AppName}"; Filename: "{app}\{#AppExe}"
Name: "{group}\Uninstall {#AppName}"; Filename: "{uninstallexe}"
Name: "{autodesktop}\{#AppName}"; Filename: "{app}\{#AppExe}"; Tasks: desktopicon

[Registry]
Root: HKCU; Subkey: "Software\Microsoft\Windows\CurrentVersion\Run"; ValueType: string; ValueName: "{#AppName}"; \
    ValueData: """{app}\{#AppExe}"" --tray"; Flags: uninsdeletevalue; Tasks: autostart

[Run]
Filename: "{app}\{#AppExe}"; Description: "{cm:LaunchProgram,{#AppName}}"; Flags: nowait postinstall skipifsilent

[UninstallRun]
Filename: "{cmd}"; Parameters: "/C taskkill /IM {#AppExe} /F"; Flags: runhidden waituntilterminated; RunOnceId: "KillApp"
; The app was force-closed: unmute any apps it had silenced.
Filename: "{app}\{#AppExe}"; Parameters: "--restore-audio"; Flags: runhidden waituntilterminated; RunOnceId: "RestoreAudio"

[UninstallDelete]
Type: filesandordirs; Name: "{userappdata}\{#AppName}"
