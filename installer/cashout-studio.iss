; Cashout Studio setup wizard. Built by build_installer.py, which stages the payload
; and passes PayloadDir/OutputDir/AppVersion/Edition in with /D - nothing here depends
; on where the repo happens to live.
;
; Installs per-user into {localappdata}\Programs\Cashout Studio rather than Program
; Files, and deliberately so: the app keeps its database, generated audio and
; imported voices next to its own executable, which a non-elevated process
; cannot write inside Program Files.
;
; Three editions, one application. The edition decides which components are
; installed - not merely which tabs are drawn - and is recorded in edition.json
; so the running app knows what it is. Core installs no AI runtime at all.

#define AppName "Cashout Studio"
#define AppPublisher "Cashout Studio"
#define AppURL "https://github.com/funstryy/cashout-studio"
#define AppExe "CashoutStudio.exe"
#ifndef Edition
  #define Edition "complete"
#endif

[Setup]
AppId={{8F4C2A31-6E7D-4B29-9A15-7C3E8D6F1B04}
AppName={#AppName}
AppVersion={#AppVersion}
AppPublisher={#AppPublisher}
AppPublisherURL={#AppURL}
VersionInfoVersion={#AppVersion}.0
VersionInfoCompany={#AppPublisher}
VersionInfoDescription={#AppName} Setup ({#Edition})
VersionInfoProductName={#AppName}
VersionInfoProductVersion={#AppVersion}
DefaultDirName={localappdata}\Programs\{#AppName}
DefaultGroupName={#AppName}
DisableProgramGroupPage=yes
PrivilegesRequired=lowest
OutputDir={#OutputDir}
OutputBaseFilename=CashoutStudio-{#AppVersion}-{#Edition}
; No SetupIconFile: the app has no .ico yet, and SetupIconFile only accepts
; one (pointing it at the .exe fails with "resource update error"). The
; uninstall entry can take the exe directly and pull the icon out of it.
UninstallDisplayIcon={app}\{#AppExe}
Compression=lzma2/max
SolidCompression=yes
WizardStyle=modern
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
LicenseFile={#LicenseFile}
DisableWelcomePage=no

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"

; The three editions. Selecting one selects its components; the component page
; still lets someone add or drop an optional piece afterwards.
[Types]
Name: "core"; Description: "Core - the DAW and multiplayer only (smallest; recommended for 8 GB PCs)"
Name: "producer"; Description: "Producer - the DAW, multiplayer, stem separation and Treblo"
Name: "complete"; Description: "Complete - everything, including all existing AI tools"

[Components]
Name: "daw"; Description: "Cashout Studio DAW, mixer, plugin host and multiplayer"; Types: core producer complete; Flags: fixed
Name: "separation"; Description: "Stem separation and UVR-style ensemble (existing implementation)"; Types: producer complete
Name: "treblo"; Description: "Treblo integration (API-based; no local model)"; Types: producer complete
Name: "ai_runtime"; Description: "AI engine runtime and model specifications"; Types: producer complete
Name: "ai_generation"; Description: "AI music generation (ACE-Step, YuE2, Stable Audio)"; Types: complete
Name: "ai_voices"; Description: "AI voices and voice conversion"; Types: complete
Name: "ai_lora"; Description: "LoRA training tools"; Types: complete
Name: "ai_midi"; Description: "Audio-to-MIDI transcription"; Types: complete

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"; Flags: unchecked

[Files]
; The application itself - every edition.
Source: "{#PayloadDir}\app\*"; DestDir: "{app}"; Components: daw; Flags: ignoreversion recursesubdirs createallsubdirs
; The AI engine binaries and model specs exist only in the payloads that were
; staged with them; build_installer.py refuses to claim a component it cannot
; actually fill.
Source: "{#PayloadDir}\engines\*"; DestDir: "{app}\engines"; Components: ai_runtime; Flags: ignoreversion recursesubdirs createallsubdirs skipifsourcedoesntexist
Source: "{#PayloadDir}\ffmpeg\*"; DestDir: "{app}\ffmpeg"; Components: ai_runtime or separation or ai_midi; Flags: ignoreversion recursesubdirs createallsubdirs skipifsourcedoesntexist

[Icons]
Name: "{group}\{#AppName}"; Filename: "{app}\{#AppExe}"
Name: "{autodesktop}\{#AppName}"; Filename: "{app}\{#AppExe}"; Tasks: desktopicon

[Run]
Filename: "{app}\{#AppExe}"; Description: "{cm:LaunchProgram,{#AppName}}"; Flags: nowait postinstall skipifsilent

[Code]
var
  ModelsPage: TInputDirWizardPage;

function ExistingEngineGuess(): String;
var
  Candidate: String;
begin
  Result := '';
  // {%USERPROFILE} reads the environment variable; {userprofile} is not an
  // Inno constant and raises "Unknown constant" at startup.
  Candidate := ExpandConstant('{%USERPROFILE}\Cashout Studio\engines\audio.cpp');
  if DirExists(Candidate + '\models') then
    Result := Candidate;
end;

procedure InitializeWizard;
begin
  // The model weights are not in this installer. Anyone who already has them
  // (a previous install, or a source checkout) should be able to point at
  // them instead of downloading them a second time. The page sits after the
  // component page so it can be skipped entirely when no AI component is in
  // the selected edition.
  ModelsPage := CreateInputDirPage(
    wpSelectComponents,
    'Engine models',
    'Where should Cashout Studio look for its AI models?',
    'The models are large and are downloaded separately, not bundled here.' + #13#10 + #13#10 +
    'If you already have an audio.cpp folder with a "models" subfolder, point Setup at it and this install will use those files.' + #13#10 + #13#10 +
    'Leave it as-is to install a fresh, empty engine folder - you can fetch the models afterwards.',
    False, '');
  ModelsPage.Add('');
  ModelsPage.Values[0] := ExistingEngineGuess();
end;

function ShouldSkipPage(PageID: Integer): Boolean;
begin
  // Core has no AI runtime, so asking where its models live would be nonsense.
  Result := (PageID = ModelsPage.ID) and (not IsComponentSelected('ai_runtime'));
end;

function EngineDir(): String;
begin
  Result := Trim(ModelsPage.Values[0]);
  if (Result = '') or (not DirExists(Result)) then
    Result := ExpandConstant('{app}\engines\audio.cpp');
end;

function EditionName(): String;
begin
  if IsComponentSelected('ai_generation') then
    Result := 'complete'
  else if IsComponentSelected('separation') or IsComponentSelected('ai_runtime') then
    Result := 'producer'
  else
    Result := 'core';
end;

procedure WriteEnvFile();
var
  EnvPath: String;
  Lines: TArrayOfString;
  Count: Integer;
begin
  EnvPath := ExpandConstant('{app}\.env');
  // Never overwrite on an upgrade: this file is where someone puts the paths
  // they tuned for their own machine.
  if not FileExists(EnvPath) then
  begin
    Count := 1;
    SetArrayLength(Lines, 2);
    Lines[0] := '# Written by the Cashout Studio installer. Safe to edit.';
    if IsComponentSelected('ai_runtime') then
    begin
      Lines[Count] := 'YUE2_DIR=' + EngineDir();
      Count := Count + 1;
      SetArrayLength(Lines, Count + 1);
      Lines[Count - 1] := 'FFMPEG_BIN_DIR=' + ExpandConstant('{app}\ffmpeg\bin');
    end;
    SetArrayLength(Lines, Count);
    SaveStringsToFile(EnvPath, Lines, False);
  end;
end;

procedure WriteEditionFile();
var
  Lines: TArrayOfString;
begin
  SetArrayLength(Lines, 3);
  Lines[0] := '{';
  Lines[1] := '  "edition": "' + EditionName() + '"';
  Lines[2] := '}';
  SaveStringsToFile(ExpandConstant('{app}\edition.json'), Lines, False);
end;

procedure CurStepChanged(CurStep: TSetupStep);
begin
  if CurStep = ssPostInstall then
  begin
    WriteEnvFile();
    WriteEditionFile();
  end;
end;

procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
var
  DataDir: String;
begin
  if CurUninstallStep <> usPostUninstall then
    exit;
  DataDir := ExpandConstant('{app}\data');
  if not DirExists(DataDir) then
    exit;
  // A silent uninstall has nobody to answer a prompt - /SUPPRESSMSGBOXES does
  // not cover MsgBox from [Code], so asking here hangs the uninstaller on an
  // invisible dialog forever. Unattended means keep the data.
  if UninstallSilent then
    exit;
  // Generated tracks, imported voices and the library database live here.
  // Deleting someone's work silently because they uninstalled the app that
  // made it is not a decision for the uninstaller to take on its own.
  if MsgBox('Also delete your Cashout Studio library?' + #13#10 + #13#10 +
            'This removes generated tracks, imported voices and the track database in:' + #13#10 +
            DataDir + #13#10 + #13#10 +
            'Choose No to keep it for a future install.',
            mbConfirmation, MB_YESNO or MB_DEFBUTTON2) = IDYES then
    DelTree(DataDir, True, True, True);
end;
