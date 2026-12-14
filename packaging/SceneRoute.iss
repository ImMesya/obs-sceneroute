[Setup]
AppId=SceneRoute.OBS
AppName=SceneRoute for OBS Studio
AppVersion={#AppVersion}
DefaultDirName={commonappdata}\obs-studio\plugins\sceneroute
DisableDirPage=yes
DisableProgramGroupPage=yes
UsePreviousAppDir=no
PrivilegesRequired=admin
ArchitecturesAllowed=x64os
ArchitecturesInstallIn64BitMode=x64os
AppMutex=OBSStudioCore
CloseApplications=no
RestartApplications=no
Compression=lzma2
SolidCompression=yes
WizardStyle=modern

[Files]
Source: "{#PackageRoot}\sceneroute\sceneroute.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#PackageRoot}\sceneroute\data\locale\en-US.ini"; DestDir: "{app}\data\locale"; Flags: ignoreversion
Source: "{#PackageRoot}\sceneroute\data\locale\ru-RU.ini"; DestDir: "{app}\data\locale"; Flags: ignoreversion
Source: "{#PackageRoot}\LICENSE"; DestDir: "{app}"; Flags: ignoreversion

[Messages]
FinishedLabelNoIcons=SceneRoute is installed. Start OBS Studio 33.0.3 and open Docks → SceneRoute.
SetupAppRunningError=Close OBS Studio before installing SceneRoute.%n%nClick OK to check again, or Cancel to exit.
UninstallAppRunningError=Close OBS Studio before uninstalling SceneRoute.%n%nClick OK to check again, or Cancel to exit.
ConfirmUninstall=Before continuing, stop OBS and make sure you have used Tools → SceneRoute — Restore OBS routing in each collection that used SceneRoute.%n%nRemove %1?

[Code]
function GetFileAttributes(FileName: String): LongWord;
  external 'GetFileAttributesW@kernel32.dll stdcall';

function IsReparsePoint(Path: String): Boolean;
var
  Attributes: LongWord;
begin
  Attributes := GetFileAttributes(Path);
  Result := (Attributes <> $FFFFFFFF) and ((Attributes and $400) <> 0);
end;

function CheckInstallLocation: String;
var
  Path, Parent: String;
begin
  Result := '';
  Path := ExpandConstant('{app}\data\locale');
  repeat
    if IsReparsePoint(Path) then
    begin
      Result := 'The SceneRoute install path contains a symbolic link or junction: ' + Path;
      Exit;
    end;
    Parent := ExtractFileDir(Path);
    if Parent = Path then
      Exit;
    Path := Parent;
  until Path = '';
end;

function CheckOBSClosed: String;
var
  Locator, Service, Processes: Variant;
begin
  Result := '';
  try
    Locator := CreateOleObject('WbemScripting.SWbemLocator');
    Service := Locator.ConnectServer('.', 'root\CIMV2');
    Processes := Service.ExecQuery('SELECT ProcessId FROM Win32_Process WHERE Name = ''obs64.exe''');
    if Processes.Count > 0 then
      Result := 'Close OBS Studio before installing or uninstalling SceneRoute.';
  except
    Log('Unable to check for OBS Studio: ' + GetExceptionMessage);
    Result := 'Setup could not check whether OBS Studio is running.';
  end;
end;

function CheckReady: String;
begin
  Result := CheckOBSClosed;
  if Result = '' then
    Result := CheckInstallLocation;
end;

function PrepareToInstall(var NeedsRestart: Boolean): String;
begin
  Result := CheckReady;
end;

function InitializeUninstall: Boolean;
var
  ErrorMessage: String;
begin
  ErrorMessage := CheckReady;
  Result := ErrorMessage = '';
  if not Result then
    SuppressibleMsgBox(ErrorMessage, mbError, MB_OK, IDOK);
end;
