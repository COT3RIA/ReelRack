; Inno Setup script for ReelRec by COTERIA (Windows)
; Build: iscc installer\windows\ReelRec.iss  (run from the repository root after the CMake build,
; ffmpeg.exe must lie in the repository root, the workflow puts it there)

#define MyAppName "ReelRec"
#define MyAppVersion "0.7.2"
#define MyAppPublisher "COTERIA"

[Setup]
AppId={{C5F0C572-AA17-4EDD-8252-E06EA92B34CA}
AppName={#MyAppName}
AppVersion={#MyAppVersion}
AppPublisher={#MyAppPublisher}
DefaultDirName={autopf}\{#MyAppName}
DisableDirPage=yes
DisableProgramGroupPage=yes
PrivilegesRequired=admin
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
OutputDir=..\..\installer_out
OutputBaseFilename=ReelRec-Setup-Windows
Compression=lzma2
SolidCompression=yes
WizardStyle=modern
UninstallDisplayName={#MyAppName}
SetupIconFile=ReelRec.ico
WizardImageFile=wizard-164.bmp,wizard-328.bmp
WizardSmallImageFile=wizard-small-55.bmp,wizard-small-110.bmp

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"
Name: "russian"; MessagesFile: "compiler:Languages\Russian.isl"

[InstallDelete]
; wipe the plugin folder first, so no leftover file from an older build stays inside it
Type: filesandordirs; Name: "{commoncf64}\VST3\ReelRec.vst3"
; old names of this plugin, so the DAW does not show two copies
Type: filesandordirs; Name: "{commoncf64}\VST3\ReelRack.vst3"
Type: filesandordirs; Name: "{commoncf64}\VST3\VertiCam.vst3"

[Files]
Source: "..\..\stage\ReelRec.vst3\*"; DestDir: "{commoncf64}\VST3\ReelRec.vst3"; Flags: recursesubdirs createallsubdirs ignoreversion
; FFmpeg turns the recording into MP4 (the plugin looks for C:\ffmpeg\bin\ffmpeg.exe); an existing copy is kept
Source: "..\..\ffmpeg.exe"; DestDir: "C:\ffmpeg\bin"; Flags: onlyifdoesntexist uninsneveruninstall
