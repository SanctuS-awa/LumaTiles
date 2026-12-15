# Windows 11 x64 安装包

在 Windows 上安装 Inno Setup 6.7.3，在项目根目录运行以下命令。

~~~powershell
.\build-widgets.cmd
.\installer\build.ps1
~~~

脚本从 CMake 读取版本号，核对便携版 EXE 的产品版本与两份许可证。以 0.1.4 为例，输入目录为 `artifacts\LumaTiles-v0.1.4-win-x64`，输出为 `artifacts\LumaTiles-v0.1.4-setup-x64.exe`。脚本会输出安装程序的 SHA-256。可用 `-Compiler` 指定 ISCC.exe 路径，用 `-ExpectedSha256` 核对待打包的 LumaTiles.exe。

安装程序将应用放在当前用户的 `%LOCALAPPDATA%\Programs\LumaTiles`，在开始菜单创建快捷方式，并注册到 Windows 已安装的应用中。升级或卸载前请在通知区域退出 LumaTiles。安装程序不会设置开机启动，卸载时保留用户数据与自行放入 `lyrics` 的歌词。
