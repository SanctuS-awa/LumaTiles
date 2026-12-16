#ifndef ReleaseVersion
  #error Run installer\build.ps1 to select the verified release directory.
#endif
#define Payload "..\artifacts\LumaTiles-v" + ReleaseVersion + "-win-x64"

[Setup]
AppId={{8FA1D425-6665-4672-822C-D423434E7A36}
AppName=LumaTiles
AppVersion={#ReleaseVersion}
AppPublisher=SanctuS-awa
AppPublisherURL=https://github.com/SanctuS-awa/LumaTiles
AppSupportURL=https://github.com/SanctuS-awa/LumaTiles/issues
VersionInfoVersion={#ReleaseVersion}.0
VersionInfoProductName=LumaTiles
VersionInfoDescription=LumaTiles 安装程序
MinVersion=10.0.22000
ArchitecturesAllowed=x64os
ArchitecturesInstallIn64BitMode=x64os
UseSetupLdr=x64
PrivilegesRequired=lowest
DefaultDirName={localappdata}\Programs\LumaTiles
DisableDirPage=yes
DisableProgramGroupPage=yes
UninstallDisplayIcon={app}\LumaTiles.exe
SetupIconFile=..\src\LumaTiles.ico
WizardStyle=modern
Compression=lzma2
SolidCompression=yes
CloseApplications=no
RestartApplications=no
OutputDir=..\artifacts
OutputBaseFilename=LumaTiles-v{#ReleaseVersion}-setup-x64

[Dirs]
Name: "{app}\lyrics"

[Files]
Source: "{#Payload}\LumaTiles.exe"; DestDir: "{app}"
Source: "{#Payload}\LICENSE"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#Payload}\liquid-glass-fidelity.LICENSE"; DestDir: "{app}"; Flags: ignoreversion

[Icons]
Name: "{userprograms}\LumaTiles"; Filename: "{app}\LumaTiles.exe"; WorkingDir: "{app}"

[Run]
Filename: "{app}\LumaTiles.exe"; Description: "启动 LumaTiles"; WorkingDir: "{app}"; Flags: nowait postinstall skipifsilent unchecked

[UninstallRun]
Filename: "{app}\LumaTiles.exe"; Parameters: "--remove-startup"; Flags: runhidden waituntilterminated skipifdoesntexist; RunOnceId: "LumaTilesLogin"

[Messages]
SetupAppTitle=安装
SetupWindowTitle=安装 %1
UninstallAppTitle=卸载
UninstallAppFullTitle=卸载 %1
ErrorTitle=错误
InformationTitle=提示
ConfirmTitle=确认
ButtonBack=上一步(&B)
ButtonNext=下一步(&N)
ButtonInstall=安装(&I)
ButtonOK=确定
ButtonCancel=取消
ButtonYes=是(&Y)
ButtonNo=否(&N)
ButtonFinish=完成(&F)
ExitSetupTitle=退出安装程序
ExitSetupMessage=安装尚未完成。要退出安装程序吗？
WizardReady=准备安装 LumaTiles
ReadyLabel1=即将为当前用户安装 [name/ver]，并在开始菜单中创建快捷方式。
ReadyLabel2a=升级前请从通知区域退出正在运行的 LumaTiles。点击「安装」继续。
ReadyLabel2b=升级前请从通知区域退出正在运行的 LumaTiles。点击「安装」继续。
ReadyMemoDir=安装位置
WizardPreparing=正在准备
PreparingDesc=正在准备安装 [name]。
WizardInstalling=正在安装
InstallingLabel=正在安装 [name]，请稍候。
StatusCreateDirs=正在创建目录…
StatusExtractFiles=正在解压文件…
StatusCreateIcons=正在创建快捷方式…
StatusCreateRegistryEntries=正在注册应用…
StatusSavingUninstall=正在保存卸载信息…
StatusRunProgram=正在完成安装…
StatusRollback=正在撤销更改…
FinishedHeadingLabel=已安装 [name]
FinishedLabel=可从开始菜单打开 [name]。单击通知区域中的应用图标即可进入设置。
FinishedLabelNoIcons=已安装 [name]。
ClickFinish=点击「完成」退出安装程序。
ConfirmUninstall=要卸载 %1 吗？本地设置、待办、特殊日期和自备歌词将保留。
WizardUninstalling=正在卸载
StatusUninstalling=正在卸载 %1…
UninstallStatusLabel=正在卸载 %1，请稍候。
UninstalledAll=已卸载 %1。
UninstalledMost=已卸载 %1，部分文件仍在使用中。请退出应用后检查安装目录。

[Code]
const
  LumaRunKey = 'Software\Microsoft\Windows\CurrentVersion\Run';

procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
var
  Command: String;
begin
  if CurUninstallStep <> usUninstall then Exit;
  if RegQueryStringValue(HKEY_CURRENT_USER, LumaRunKey, 'LumaTiles', Command) then
    if Command = '"' + ExpandConstant('{app}\LumaTiles.exe') + '" --startup' then
      RegDeleteValue(HKEY_CURRENT_USER, LumaRunKey, 'LumaTiles');
end;
