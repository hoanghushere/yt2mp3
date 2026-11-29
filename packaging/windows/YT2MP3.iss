#ifndef MyAppVersion
  #define MyAppVersion "1.0.0"
#endif

#ifndef ArtefactsDir
  #define ArtefactsDir "..\..\build\YT2MP3_artefacts\Release"
#endif

#ifndef RepoRoot
  #define RepoRoot "..\.."
#endif

#ifndef OutDir
  #define OutDir "..\..\dist"
#endif

#define MyAppName "YT2MP3"
#define MyAppPublisher "YT2MP3"
#define MyAppURL "https://github.com/hoanghushere/yt2mp3"
#define MyAppExeName "YT2MP3.exe"

[Setup]
AppId={{9C8E4B52-6F71-4A1E-9E2B-7B1A4A3C8D10}
AppName={#MyAppName}
AppVersion={#MyAppVersion}
AppPublisher={#MyAppPublisher}
AppPublisherURL={#MyAppURL}
AppSupportURL={#MyAppURL}
DefaultDirName={autopf}\{#MyAppName}
DefaultGroupName={#MyAppName}
AllowNoIcons=yes
ArchitecturesAllowed=x64
ArchitecturesInstallIn64BitMode=x64
PrivilegesRequired=admin
OutputDir={#OutDir}
OutputBaseFilename=YT2MP3-{#MyAppVersion}-Windows-x64-Setup
Compression=lzma2/ultra64
SolidCompression=yes
WizardStyle=modern
UninstallDisplayIcon={app}\{#MyAppExeName}

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"

[Types]
Name: "full"; Description: "Full installation (VST3 Plugin + Standalone App)"
Name: "vst3only"; Description: "VST3 Plugin only (Ableton Live)"
Name: "custom"; Description: "Custom installation"; Flags: iscustom

[Components]
Name: "vst3"; Description: "YT2MP3 VST3 Plugin (C:\Program Files\Common Files\VST3)"; Types: full vst3only custom; Flags: checkablealone
Name: "standalone"; Description: "YT2MP3 Standalone Application"; Types: full custom

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"; Components: standalone; Flags: unchecked

[Files]
Source: "{#ArtefactsDir}\VST3\YT2MP3.vst3\*"; DestDir: "{commoncf64}\VST3\YT2MP3.vst3"; Components: vst3; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "{#ArtefactsDir}\Standalone\{#MyAppExeName}"; DestDir: "{app}"; Components: standalone; Flags: ignoreversion
Source: "{#RepoRoot}\README.md"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#RepoRoot}\LICENSE"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#RepoRoot}\THIRD_PARTY_NOTICES.md"; DestDir: "{app}"; Flags: ignoreversion

[Icons]
Name: "{group}\{#MyAppName}"; Filename: "{app}\{#MyAppExeName}"; Components: standalone
Name: "{group}\{cm:UninstallProgram,{#MyAppName}}"; Filename: "{uninstallexe}"; Components: standalone
Name: "{autodesktop}\{#MyAppName}"; Filename: "{app}\{#MyAppExeName}"; Components: standalone; Tasks: desktopicon

[Run]
Filename: "{app}\{#MyAppExeName}"; Description: "{cm:LaunchProgram,{#StringChange(MyAppName, '&', '&&')}}"; Components: standalone; Flags: nowait postinstall skipifsilent unchecked

[Code]
procedure CurStepChanged(CurStep: TSetupStep);
begin
  if CurStep = ssPostInstall then
  begin
    { Note for users: yt-dlp and ffmpeg are invoked externally by YT2MP3 at runtime. }
  end;
end;
