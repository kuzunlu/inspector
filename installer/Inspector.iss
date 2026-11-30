; Installer for Inspector, made with Inno Setup 6 (https://jrsoftware.org/isinfo.php).
; release.ps1 builds it after the checks:
;   ISCC /DAppVersion=0.1.0 installer\Inspector.iss
; It installs the VST3 into the standard VST3 folder and the standalone app into Program Files (with a Start menu
; entry). Inspector Test FX (only for the checks) is not installed.

#ifndef AppVersion
  #define AppVersion "0.0.0"
#endif

#ifndef BuildDir
  #define BuildDir "..\build\Inspector_artefacts\Release"
#endif

[Setup]
; Never change AppId: Windows uses it to recognise updates of the same program.
AppId={{BA40C5B1-40FC-4F00-8315-C519739904EA}
AppName=Inspector
AppVersion={#AppVersion}
AppPublisher=Kursat
DefaultDirName={autopf}\Inspector
DisableDirPage=yes
DisableProgramGroupPage=yes
PrivilegesRequired=admin
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
OutputDir=..\build\installer
OutputBaseFilename=Inspector-Setup-{#AppVersion}
Compression=lzma2
SolidCompression=yes
WizardStyle=modern
CloseApplications=yes
UninstallDisplayName=Inspector
UninstallDisplayIcon={app}\Inspector.exe

[Files]
Source: "{#BuildDir}\VST3\Inspector.vst3\*"; DestDir: "{commoncf64}\VST3\Inspector.vst3"; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "{#BuildDir}\Standalone\Inspector.exe"; DestDir: "{app}"; Flags: ignoreversion

[Icons]
Name: "{autoprograms}\Inspector"; Filename: "{app}\Inspector.exe"

[UninstallDelete]
Type: filesandordirs; Name: "{commoncf64}\VST3\Inspector.vst3"

[Run]
Filename: "{app}\Inspector.exe"; Description: "Start the Inspector app now"; Flags: postinstall nowait skipifsilent unchecked
