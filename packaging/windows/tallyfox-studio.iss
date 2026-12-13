; Tallyfox Studio - Windows installer (Inno Setup 6)
;
; Built on CI by .github/scripts/Package-Windows.ps1:
;   iscc /DAppVersion=<ver> /DSourceDir=<release\Config> /DOutputDir=<release> /DOutputName=<name> tallyfox-studio.iss
;
; It installs the same files as the release zip, into the same place:
;   C:\ProgramData\obs-studio\plugins\tallyfox-studio\tallyfox-studio.dll   (OBS 33 and newer)
;   C:\ProgramData\obs-studio\plugins\tallyfox-studio\bin\64bit\...         (OBS 31 and 32)
;   C:\ProgramData\obs-studio\plugins\tallyfox-studio\data\...
; so the built-in updater keeps working on an installed copy.

#ifndef AppVersion
  #define AppVersion "0.0.0"
#endif
#ifndef SourceDir
  #define SourceDir "..\..\release\RelWithDebInfo"
#endif
#ifndef OutputDir
  #define OutputDir "..\..\release"
#endif
#ifndef OutputName
  #define OutputName "tallyfox-studio-" + AppVersion + "-windows-x64-setup"
#endif

[Setup]
AppId={{0566B29F-4BF6-4FB9-A810-852F088E7C44}
AppName=Tallyfox Studio
AppVersion={#AppVersion}
AppVerName=Tallyfox Studio {#AppVersion}
AppPublisher=Tallyfox contributors
AppPublisherURL=https://github.com/balzer45/Tallyfox-Studio
AppSupportURL=https://github.com/balzer45/Tallyfox-Studio/issues
AppUpdatesURL=https://github.com/balzer45/Tallyfox-Studio/releases
DefaultDirName={commonappdata}\obs-studio\plugins\tallyfox-studio
DisableDirPage=yes
DisableProgramGroupPage=yes
DisableWelcomePage=no
UsePreviousAppDir=no
PrivilegesRequired=admin
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0
CloseApplications=no
RestartApplications=no
OutputDir={#OutputDir}
OutputBaseFilename={#OutputName}
Compression=lzma2/max
SolidCompression=yes
WizardStyle=modern
UninstallDisplayName=Tallyfox Studio (OBS plugin)

[Messages]
WelcomeLabel1=Install Tallyfox Studio
WelcomeLabel2=This adds Tallyfox Studio to OBS Studio (version 31 or newer).%n%nIf OBS Studio is open, close it before you continue.
FinishedHeadingLabel=Tallyfox Studio is installed
FinishedLabelNoIcons=Start OBS Studio: the Tallyfox Studio window opens by itself. It is also under Tools > Tallyfox Studio in OBS.
FinishedLabel=Start OBS Studio: the Tallyfox Studio window opens by itself. It is also under Tools > Tallyfox Studio in OBS.

[Files]
Source: "{#SourceDir}\tallyfox-studio\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs

[UninstallDelete]
Type: filesandordirs; Name: "{app}"

[Run]
Filename: "{code:ObsExe}"; WorkingDir: "{code:ObsBinDir}"; Description: "Start OBS Studio now"; Flags: postinstall nowait skipifsilent runasoriginaluser; Check: HaveObs

[Code]
var
  ObsDir: String;

function ObsExeIn(Dir: String): Boolean;
begin
  Result := (Dir <> '') and FileExists(AddBackslash(Dir) + 'bin\64bit\obs64.exe');
end;

{ OBS Studio's own installer stores its folder in HKLM\SOFTWARE\OBS Studio }
function FindObs: String;
var
  P: String;
begin
  Result := '';
  if RegQueryStringValue(HKLM64, 'SOFTWARE\OBS Studio', '', P) and ObsExeIn(P) then
    Result := P
  else if RegQueryStringValue(HKLM32, 'SOFTWARE\OBS Studio', '', P) and ObsExeIn(P) then
    Result := P
  else if ObsExeIn(ExpandConstant('{commonpf64}\obs-studio')) then
    Result := ExpandConstant('{commonpf64}\obs-studio');
  if Result <> '' then
    Result := RemoveBackslashUnlessRoot(Result);
end;

function HaveObs: Boolean;
begin
  Result := ObsDir <> '';
end;

function ObsExe(Param: String): String;
begin
  Result := ObsDir + '\bin\64bit\obs64.exe';
end;

function ObsBinDir(Param: String): String;
begin
  Result := ObsDir + '\bin\64bit';
end;

function ObsRunning: Boolean;
var
  Locator, Service, Found: Variant;
begin
  Result := False;
  try
    Locator := CreateOleObject('WbemScripting.SWbemLocator');
    Service := Locator.ConnectServer('.', 'root\CIMV2');
    Found := Service.ExecQuery('SELECT ProcessId FROM Win32_Process WHERE Name = ''obs64.exe''');
    Result := Found.Count > 0;
  except
    Result := False;
  end;
end;

{ Ask until OBS is closed. Returns False when the user gives up. }
function WaitForObsClosed(Silent: Boolean): Boolean;
begin
  Result := True;
  while ObsRunning do
  begin
    if Silent then
    begin
      Result := False;
      Exit;
    end;
    if MsgBox('OBS Studio is open.' + #13#10#13#10 +
              'Close OBS Studio (File > Exit), then click Retry.',
              mbInformation, MB_RETRYCANCEL) = IDCANCEL then
    begin
      Result := False;
      Exit;
    end;
  end;
end;

{ Clean up copies from earlier hand installs that OBS would either not load
  or load twice. Only Tallyfox Studio's own files are touched. }
procedure RemoveStrayCopies;
var
  Plugins: String;
  Rec: TFindRec;
begin
  Plugins := ExpandConstant('{commonappdata}\obs-studio\plugins');

  { the release zip unzipped "into a folder named after the zip" }
  if FindFirst(Plugins + '\tallyfox-studio-*-windows-x64', Rec) then
  begin
    try
      repeat
        if (Rec.Attributes and FILE_ATTRIBUTE_DIRECTORY) <> 0 then
          DelTree(Plugins + '\' + Rec.Name, True, True, True);
      until not FindNext(Rec);
    finally
      FindClose(Rec);
    end;
  end;

  { the release zip unzipped inside plugins\tallyfox-studio (one level too deep) }
  DelTree(Plugins + '\tallyfox-studio\tallyfox-studio', True, True, True);

  { a copy dropped into OBS's program folder would load next to this one }
  if ObsDir <> '' then
  begin
    DeleteFile(ObsDir + '\obs-plugins\64bit\tallyfox-studio.dll');
    DeleteFile(ObsDir + '\obs-plugins\64bit\tallyfox-studio.pdb');
    DelTree(ObsDir + '\data\obs-plugins\tallyfox-studio', True, True, True);
  end;
end;

function InitializeSetup: Boolean;
var
  Version: String;
  Major: Integer;
begin
  Result := True;
  ObsDir := FindObs;
  if ObsDir = '' then
  begin
    if not WizardSilent then
      Result := MsgBox('OBS Studio was not found on this computer.' + #13#10#13#10 +
                       'Tallyfox Studio is a plugin for OBS Studio 31 or newer. ' +
                       'Install OBS Studio first (obsproject.com), then run this setup again.' + #13#10#13#10 +
                       'Install Tallyfox Studio anyway?',
                       mbConfirmation, MB_YESNO or MB_DEFBUTTON2) = IDYES;
  end
  else if GetVersionNumbersString(ObsExe(''), Version) then
  begin
    Major := StrToIntDef(Copy(Version, 1, Pos('.', Version) - 1), 0);
    if (Major > 0) and (Major < 31) and not WizardSilent then
      Result := MsgBox('This computer has OBS Studio ' + Version + '.' + #13#10#13#10 +
                       'Tallyfox Studio needs OBS Studio 31 or newer and will not load until ' +
                       'OBS Studio is updated (obsproject.com).' + #13#10#13#10 +
                       'Install Tallyfox Studio anyway?',
                       mbConfirmation, MB_YESNO) = IDYES;
  end;
end;

function PrepareToInstall(var NeedsRestart: Boolean): String;
begin
  Result := '';
  if not WaitForObsClosed(WizardSilent) then
  begin
    Result := 'OBS Studio is still open. Close OBS Studio and run this setup again.';
    Exit;
  end;
  RemoveStrayCopies;
end;

function InitializeUninstall: Boolean;
begin
  Result := WaitForObsClosed(UninstallSilent);
  if not Result and not UninstallSilent then
    MsgBox('Close OBS Studio, then uninstall Tallyfox Studio again.', mbInformation, MB_OK);
end;
