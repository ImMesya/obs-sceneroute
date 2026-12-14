[Setup]
AppId={code:GetSceneRouteAppId}
AppName=SceneRoute for OBS Studio
AppVersion={#AppVersion}
DefaultDirName={commonappdata}\obs-studio\plugins\sceneroute
LicenseFile={#PackageRoot}\LICENSE
DisableDirPage=yes
DisableProgramGroupPage=yes
UsePreviousAppDir=no
UsePreviousLanguage=no
UninstallDisplayName={code:GetUninstallDisplayName}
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
Source: "{#PackageRoot}\sceneroute\data\manifest.json"; DestDir: "{app}\data"; Flags: ignoreversion
Source: "{#PackageRoot}\sceneroute\data\locale\*.ini"; DestDir: "{app}\data\locale"; Flags: ignoreversion
Source: "{#PackageRoot}\LICENSE"; DestDir: "{app}"; Flags: ignoreversion

[Languages]
Name: "en"; MessagesFile: "compiler:Default.isl"
Name: "ru"; MessagesFile: "compiler:Languages\Russian.isl"

[Messages]
en.FinishedLabelNoIcons=SceneRoute is installed. Start the selected OBS Studio and open Docks → SceneRoute. For a portable installation, start OBS in portable mode.
en.SetupAppRunningError=Close OBS Studio before installing SceneRoute.%n%nClick OK to check again, or Cancel to exit.
en.UninstallAppRunningError=Close OBS Studio before uninstalling SceneRoute.%n%nClick OK to check again, or Cancel to exit.
en.ConfirmUninstall=Before continuing, stop OBS and make sure you have used Tools → SceneRoute — Restore OBS routing in each collection that used SceneRoute.%n%nRemove %1?
ru.FinishedLabelNoIcons=SceneRoute установлен. Запустите выбранный OBS Studio и откройте «Док-панели → SceneRoute». Портативный OBS нужно запускать в портативном режиме.
ru.SetupAppRunningError=Закройте OBS Studio перед установкой SceneRoute.%n%nНажмите «ОК» для повторной проверки или «Отмена» для выхода.
ru.UninstallAppRunningError=Закройте OBS Studio перед удалением SceneRoute.%n%nНажмите «ОК» для повторной проверки или «Отмена» для выхода.
ru.ConfirmUninstall=Перед удалением остановите OBS и убедитесь, что вы восстановили маршруты в меню «Инструменты → SceneRoute» в каждой коллекции, где использовали плагин.%n%nУдалить %1?

[CustomMessages]
en.ObsTitle=Select OBS Studio
en.ObsDescription=Choose the OBS Studio installation you want to use with SceneRoute.
en.ObsPrompt=Browse to bin\64bit\obs64.exe inside the OBS Studio folder you want to use. SceneRoute requires OBS Studio {#MinObsVersion} or later for Windows x64.
en.ObsExe=OBS Studio executable
en.ObsFilter=OBS Studio executable (obs64.exe)
en.InvalidObs=Select an existing bin\64bit\obs64.exe inside an OBS Studio installation.
en.WrongVersion=SceneRoute requires OBS Studio {#MinObsVersion} or later for Windows x64. The selected file reports version %1.
en.ModeTitle=Select the installation scope
en.ModeDescription=Choose how you start the selected copy of OBS Studio.
en.ModePrompt=Standard OBS and Steam share the plugin folder in ProgramData. Choose Portable for an isolated copy that you launch with a portable-mode marker or --portable.
en.SharedMode=Standard or Steam (shared across regular OBS installations)
en.PortableMode=Portable (only the selected portable copy)
en.InvalidMode=Use standard or portable as the value of /OBSMode.
en.ReadyPlugin=Components
en.ReadyFiles=SceneRoute %1 plugin, translations, and GPL v2 license
en.ReadyObs=Selected OBS Studio (%1)
en.ReadyMode=Installation scope
en.ReadyLocation=Plugin destination
en.UnsafePath=The plugin installation path contains a symbolic link or junction.%n%1
en.ObsRunning=Close OBS Studio before installing or uninstalling SceneRoute.
en.ObsCheckFailed=Setup could not check whether OBS Studio is running.
ru.ObsTitle=Выбор OBS Studio
ru.ObsDescription=Выберите экземпляр OBS Studio, с которым вы будете использовать SceneRoute.
ru.ObsPrompt=Укажите файл bin\64bit\obs64.exe в папке нужного OBS Studio. Для SceneRoute требуется OBS Studio {#MinObsVersion} или новее для Windows x64.
ru.ObsExe=Исполняемый файл OBS Studio
ru.ObsFilter=Исполняемый файл OBS Studio (obs64.exe)
ru.InvalidObs=Выберите существующий файл bin\64bit\obs64.exe в папке OBS Studio.
ru.WrongVersion=Для SceneRoute требуется OBS Studio {#MinObsVersion} или новее для Windows x64. Версия выбранного файла: %1.
ru.ModeTitle=Область установки
ru.ModeDescription=Выберите, как вы запускаете этот экземпляр OBS Studio.
ru.ModePrompt=Обычный OBS и версия из Steam используют общую папку плагинов в ProgramData. Для отдельной копии, которую вы запускаете с файлом портативного режима или параметром --portable, выберите портативный режим.
ru.SharedMode=Обычный OBS или Steam (общая папка плагинов)
ru.PortableMode=Портативный режим (только выбранный экземпляр)
ru.InvalidMode=Для /OBSMode укажите standard или portable.
ru.ReadyPlugin=Компоненты
ru.ReadyFiles=Плагин SceneRoute %1, переводы и лицензия GPL v2
ru.ReadyObs=Выбранный OBS Studio (%1)
ru.ReadyMode=Область установки
ru.ReadyLocation=Папка установки плагина
ru.UnsafePath=Путь установки плагина содержит символическую ссылку или точку соединения.%n%1
ru.ObsRunning=Закройте OBS Studio перед установкой или удалением SceneRoute.
ru.ObsCheckFailed=Не удалось проверить, запущен ли OBS Studio.

[Code]
const
  SceneRouteAppId = 'SceneRoute.OBS';
  ObsExeSuffix = '\bin\64bit\obs64.exe';

var
  ObsPage: TInputFileWizardPage;
  ModePage: TInputOptionWizardPage;
  SelectedObs, SelectedObsVersion, ObsRoot, TargetDir, RequestedMode: String;
  MinObsVersion: Int64;

function GetSceneRouteAppId(Param: String): String;
begin
  Result := SceneRouteAppId;
  if (TargetDir <> '') and (ModePage.SelectedValueIndex = 1) then
    Result := Result + '.Portable.' + Copy(GetSHA256OfUnicodeString(Lowercase(TargetDir)), 1, 32);
end;

function GetUninstallDisplayName(Param: String): String;
begin
  Result := 'SceneRoute for OBS Studio';
  if (TargetDir <> '') and (ModePage.SelectedValueIndex = 1) then
    Result := Result + ' (' + ObsRoot + ')';
end;

function FindDefaultObs: String;
var
  SteamPath: String;
begin
  Result := ExpandConstant('{commonpf64}\obs-studio') + ObsExeSuffix;
  if FileExists(Result) then
    Exit;

  if RegQueryStringValue(HKLM32, 'SOFTWARE\Valve\Steam', 'InstallPath', SteamPath) then
    Result := AddBackslash(SteamPath) + 'steamapps\common\OBS Studio' + ObsExeSuffix;
  if not FileExists(Result) then
    Result := '';
end;

function InitializeSetup: Boolean;
begin
  Result := StrToVersion('{#MinObsVersion}.0', MinObsVersion);
end;

procedure InitializeWizard;
begin
  ObsPage := CreateInputFilePage(wpLicense, CustomMessage('ObsTitle'), CustomMessage('ObsDescription'),
    CustomMessage('ObsPrompt'));
  ObsPage.Add(CustomMessage('ObsExe'), CustomMessage('ObsFilter') + '|obs64.exe', '.exe');
  ObsPage.Values[0] := ExpandConstant('{param:OBSExe|}');
  if ObsPage.Values[0] = '' then
    ObsPage.Values[0] := FindDefaultObs;

  ModePage := CreateInputOptionPage(ObsPage.ID, CustomMessage('ModeTitle'), CustomMessage('ModeDescription'),
    CustomMessage('ModePrompt'), True, False);
  ModePage.Add(CustomMessage('SharedMode'));
  ModePage.Add(CustomMessage('PortableMode'));
  ModePage.SelectedValueIndex := 0;
  RequestedMode := Lowercase(ExpandConstant('{param:OBSMode|}'));
end;

function SelectObs: String;
var
  Exe: String;
  Version: Int64;
  Major, Minor, Revision, Build: Word;
begin
  Result := CustomMessage('InvalidObs');
  Exe := Trim(RemoveQuotes(Trim(ObsPage.Values[0])));
  if ExtractFileDrive(Exe) = '' then
    Exit;
  Exe := ExpandFileName(Exe);
  if (CompareText(Copy(Exe, Length(Exe) - Length(ObsExeSuffix) + 1, Length(ObsExeSuffix)), ObsExeSuffix) <> 0)
    or not FileExists(Exe) or not GetPackedVersion(Exe, Version) then
    Exit;
  UnpackVersionComponents(Version, Major, Minor, Revision, Build);
  if ComparePackedVersion(Version, MinObsVersion) < 0 then
  begin
    Result := FmtMessage(CustomMessage('WrongVersion'), [VersionToStr(Version)]);
    Exit;
  end;
  if (RequestedMode <> '') and (RequestedMode <> 'standard') and (RequestedMode <> 'portable') then
  begin
    Result := CustomMessage('InvalidMode');
    Exit;
  end;

  if CompareText(SelectedObs, Exe) <> 0 then
  begin
    SelectedObs := Exe;
    SelectedObsVersion := Format('%d.%d.%d', [Major, Minor, Revision]);
    ObsRoot := ExtractFileDir(ExtractFileDir(ExtractFileDir(Exe)));
    ModePage.SelectedValueIndex := 0;
    if (RequestedMode = 'portable') or ((RequestedMode = '') and
      (FileExists(AddBackslash(ObsRoot) + 'portable_mode') or
       FileExists(AddBackslash(ObsRoot) + 'portable_mode.txt') or
       FileExists(AddBackslash(ObsRoot) + 'obs_portable_mode') or
       FileExists(AddBackslash(ObsRoot) + 'obs_portable_mode.txt'))) then
      ModePage.SelectedValueIndex := 1;
  end;
  Result := '';
end;

procedure SetTargetDirectory;
begin
  if ModePage.SelectedValueIndex = 1 then
    TargetDir := AddBackslash(ObsRoot) + 'plugins\sceneroute'
  else
    TargetDir := ExpandConstant('{commonappdata}\obs-studio\plugins\sceneroute');
  WizardForm.DirEdit.Text := TargetDir;
end;

function NextButtonClick(CurPageID: Integer): Boolean;
var
  ErrorMessage: String;
begin
  Result := True;
  if CurPageID = ObsPage.ID then
  begin
    ErrorMessage := SelectObs;
    Result := ErrorMessage = '';
    if not Result then
    begin
      Log(ErrorMessage);
      SuppressibleMsgBox(ErrorMessage, mbError, MB_OK, IDOK);
    end;
  end;
  if CurPageID = ModePage.ID then
    SetTargetDirectory;
end;

function UpdateReadyMemo(Space, NewLine, MemoUserInfoInfo, MemoDirInfo, MemoTypeInfo,
  MemoComponentsInfo, MemoGroupInfo, MemoTasksInfo: String): String;
var
  Scope: String;
begin
  if ModePage.SelectedValueIndex = 1 then
    Scope := CustomMessage('PortableMode')
  else
    Scope := CustomMessage('SharedMode');
  Result := CustomMessage('ReadyPlugin') + NewLine + Space +
    FmtMessage(CustomMessage('ReadyFiles'), ['{#AppVersion}']) + NewLine + NewLine +
    FmtMessage(CustomMessage('ReadyObs'), [SelectedObsVersion]) + NewLine + Space + SelectedObs + NewLine + NewLine +
    CustomMessage('ReadyMode') + NewLine + Space + Scope + NewLine + NewLine +
    CustomMessage('ReadyLocation') + NewLine + Space + TargetDir;
end;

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
      Result := FmtMessage(CustomMessage('UnsafePath'), [Path]);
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
      Result := CustomMessage('ObsRunning');
  except
    Log('Unable to check for OBS Studio: ' + GetExceptionMessage);
    Result := CustomMessage('ObsCheckFailed');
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
  Result := SelectObs;
  if Result = '' then
  begin
    SetTargetDirectory;
    Result := CheckReady;
  end;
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
