#ifndef AppVersion
  #define AppVersion "3.0.1"
#endif
#ifndef BuildDir
  #define BuildDir "..\build\Release"
#endif
#ifndef OutputDir
  #define OutputDir "..\dist"
#endif

#define AppName "ScreenResy"
#define AppPublisher "Joe Farrell"
#define AppURL "https://github.com/bommerts/ScreenResy"
#define AppExeName "ScreenResy.exe"

[Setup]
AppId={{8F9C3F1E-5B62-4C9A-9D8A-4A72D6B8E513}
AppName={#AppName}
AppVersion={#AppVersion}
AppVerName={#AppName} {#AppVersion}
AppPublisher={#AppPublisher}
AppPublisherURL={#AppURL}
AppSupportURL={#AppURL}/issues
AppUpdatesURL={#AppURL}/releases
VersionInfoVersion={#AppVersion}.0
DefaultDirName={autopf}\{#AppName}
DefaultGroupName={#AppName}
AllowNoIcons=yes
LicenseFile=..\LICENSE
PrivilegesRequired=lowest
PrivilegesRequiredOverridesAllowed=dialog
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
SetupIconFile=..\src\ScreenResy.ico
UninstallDisplayIcon={app}\{#AppExeName}
UninstallDisplayName={#AppName}
OutputDir={#OutputDir}
OutputBaseFilename={#AppName}-{#AppVersion}-Setup
Compression=lzma2/max
SolidCompression=yes
WizardStyle=modern
ChangesEnvironment=yes

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"

[Tasks]
Name: "addtopath"; Description: "Add {#AppName} to PATH (run {#AppName} from any terminal)"; GroupDescription: "Command line:"
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"; Flags: unchecked

[Files]
Source: "{#BuildDir}\{#AppExeName}"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\README.md"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\LICENSE"; DestDir: "{app}"; Flags: ignoreversion

[Icons]
Name: "{group}\{#AppName}"; Filename: "{app}\{#AppExeName}"
Name: "{group}\Uninstall {#AppName}"; Filename: "{uninstallexe}"
Name: "{autodesktop}\{#AppName}"; Filename: "{app}\{#AppExeName}"; Tasks: desktopicon

[Run]
Filename: "{app}\{#AppExeName}"; Description: "{cm:LaunchProgram,{#StringChange(AppName, '&', '&&')}}"; Flags: nowait postinstall skipifsilent

[Code]
const
  EnvKeyUser = 'Environment';
  EnvKeyMachine = 'SYSTEM\CurrentControlSet\Control\Session Manager\Environment';
  OwnerKey = 'Software\ScreenResy';
  OwnerValue = 'InstallerPathEntry';

function EnvRootKey: Integer;
begin
  if IsAdminInstallMode then
    Result := HKEY_LOCAL_MACHINE
  else
    Result := HKEY_CURRENT_USER;
end;

function EnvSubKey: String;
begin
  if IsAdminInstallMode then
    Result := EnvKeyMachine
  else
    Result := EnvKeyUser;
end;

function NormalizeDir(const Dir: String): String;
begin
  Result := Trim(Dir);
  while (Length(Result) > 1) and (Result[Length(Result)] = '\') do
    Delete(Result, Length(Result), 1);
end;

{ Locate a whole entry. Preserve the rest of PATH exactly, including empty entries. }
function FindEntry(const Paths, Target: String; var Start, Count: Integer): Boolean;
var
  I: Integer;
begin
  Result := False;
  Start := 1;
  for I := 1 to Length(Paths) + 1 do
  begin
    if (I > Length(Paths)) or (Paths[I] = ';') then
    begin
      Count := I - Start;
      if CompareText(NormalizeDir(Copy(Paths, Start, Count)), Target) = 0 then
      begin
        Result := True;
        Exit;
      end;
      Start := I + 1;
    end;
  end;
end;

procedure AddToPath(const Dir: String);
var
  Paths, Target, Original: String;
  Start, Count: Integer;
begin
  Target := NormalizeDir(Dir);
  if (Target = '') or (Pos(';', Target) > 0) then
    Exit;

  Paths := '';
  if RegValueExists(EnvRootKey, EnvSubKey, 'Path') and
     not RegQueryStringValue(EnvRootKey, EnvSubKey, 'Path', Paths) then
  begin
    Log('Could not read PATH. Leaving it unchanged.');
    Exit;
  end;
  { A repair must keep an existing ownership record, but never claim a user entry. }
  if FindEntry(Paths, Target, Start, Count) then
    Exit;

  Original := Paths;
  if (Paths <> '') and (Paths[Length(Paths)] <> ';') then
    Paths := Paths + ';';
  if not RegWriteExpandStringValue(EnvRootKey, EnvSubKey, 'Path', Paths + Target) then
  begin
    Log('Could not add ScreenResy to PATH.');
    Exit;
  end;
  if not RegWriteStringValue(EnvRootKey, OwnerKey, OwnerValue, Target) then
  begin
    Log('Could not record the PATH entry. Restoring the original PATH.');
    RegWriteExpandStringValue(EnvRootKey, EnvSubKey, 'Path', Original);
  end;
end;

procedure RemoveFromPath(const Dir: String);
var
  Paths, Owned: String;
  Start, Count: Integer;
begin
  if not RegQueryStringValue(EnvRootKey, OwnerKey, OwnerValue, Owned) or
     (Owned = '') or (CompareText(Owned, NormalizeDir(Dir)) <> 0) then
    Exit;

  if RegQueryStringValue(EnvRootKey, EnvSubKey, 'Path', Paths) and
     FindEntry(Paths, Owned, Start, Count) then
  begin
    if Start > 1 then
    begin
      Start := Start - 1;
      Count := Count + 1;
    end
    else if Count < Length(Paths) then
      Count := Count + 1;
    Delete(Paths, Start, Count);
    if not RegWriteExpandStringValue(EnvRootKey, EnvSubKey, 'Path', Paths) then
      Log('Could not remove ScreenResy from PATH.');
  end;
  RegDeleteValue(EnvRootKey, OwnerKey, OwnerValue);
  RegDeleteKeyIfEmpty(EnvRootKey, OwnerKey);
end;

procedure CurStepChanged(CurStep: TSetupStep);
begin
  if (CurStep = ssPostInstall) and WizardIsTaskSelected('addtopath') then
    AddToPath(ExpandConstant('{app}'));
end;

procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
begin
  if CurUninstallStep = usPostUninstall then
    RemoveFromPath(ExpandConstant('{app}'));
end;
