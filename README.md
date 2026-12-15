<p align="center"><img src="docs/images/LumaTiles.png" width="108" height="108" alt="LumaTiles"></p>

<h1 align="center">LumaTiles</h1>

<p align="center">Windows 11 上的液态玻璃桌面小组件</p>

<p align="center">
  <a href="https://github.com/SanctuS-awa/LumaTiles/releases/download/v0.1.0/LumaTiles-v0.1.0-setup-x64.exe"><strong>下载安装版</strong></a>
  · <a href="https://github.com/SanctuS-awa/LumaTiles/releases/download/v0.1.0/LumaTiles-v0.1.0-win-x64.zip">便携版 ZIP</a>
  · <a href="https://github.com/SanctuS-awa/LumaTiles/releases/tag/v0.1.0">v0.1.0 发布说明</a>
  · <a href="https://github.com/SanctuS-awa/LumaTiles/releases/download/v0.1.0/LumaTiles-v0.1.0-SHA256SUMS.txt">SHA-256</a>
</p>

<img align="right" src="docs/images/reminders.png" width="340" alt="提醒事项卡片里有一条未完成的「下载LumaTiles应用」，右上角是白色加号。">

在桌面看时间和天气，记下待办，给日历上的某一天标上名字。播放网易云音乐时，卡片会显示封面、歌词和播放进度。

拖动卡片，壁纸上的花枝会沿着玻璃边缘弯折。按住一角，高光跟着指针移动，松开后轻轻回弹。表盘、文字和封面独立绘制。

<br clear="right">

## 开始使用

适用于 **Windows 11 x64**。任选一种方式即可，无需管理员权限。更新前请先从通知区域退出正在运行的 LumaTiles。

- **安装版**　运行 `LumaTiles-v0.1.0-setup-x64.exe`，安装完成后从开始菜单打开 LumaTiles。可以在 Windows 的「已安装的应用」里卸载。
- **便携版**　将 `LumaTiles-v0.1.0-win-x64.zip` 解压到独立文件夹，双击里面的 `LumaTiles.exe`。

拖动卡片到喜欢的位置，靠近时会自动对齐。拖动中按 `Esc` 可以撤销。单击通知区域的 **LumaTiles** 图标，打开 **桌面小组件 → 常规**，可以分别开关五张卡片、调整整体缩放和文字颜色，排好后锁定位置。

普通窗口可以盖住卡片。需要看一眼时，在设置里点 **临时显示**，切换到其他应用后，卡片会回到桌面。

**只想要小组件？** 打开 **设置 → 程序坞 → 隐藏程序坞**。靠边和重启都不会让它出现。需要时，右键单击通知区域图标，选择 **显示程序坞**。

## 给每张卡片选尺寸

打开 **设置 → 桌面小组件 → 组件尺寸**。1 × 1 是方形，1 × 2 横向占两格。变更会立即显示在桌面上，并在下次启动时保留。

| 小组件 | 1 × 1 | 1 × 2 |
| --- | --- | --- |
| 时钟 | 指针表盘或数字时钟 | — |
| 日历 | 月历和日期标记 | 月历和特殊日期列表 |
| 提醒事项 | 紧凑清单 | 适合较长的待办 |
| 天气 | 当前天气和高低温 | 增加未来六小时预报 |
| 网易云音乐 | — | 封面、歌词和播放控制 |

<img src="docs/images/calendar-square.png" width="198" alt="方形日历，指向有圆点的日期后显示初见纪念日。"> <img src="docs/images/calendar.png" width="362" alt="横向日历，左侧标记日期，右侧列出同月的三个事件。">

### 特殊日期

在 **设置 → 桌面小组件 → 特殊日期** 里选一天，输入名称，点「添加日期」。同一天可以标记多件事。选中右边的条目可以编辑或删除。每条记录只对应选中的年月日，独立于待办清单。

桌面日历用圆点标记特殊日期，指向圆点可查看名称。横向日历最多同时列出三条当月事件。滚轮翻月，单击月份回到本月。

### 提醒事项

点右上角的 ＋ 在卡片内输入。按 `Enter` 或点 ✓ 保存，按 `Esc` 或点 × 取消。切换到其他窗口会保存非空内容。右键可以编辑或删除。

勾选时，圆环边缘的粒子聚成对勾。再点一次，对勾散开。对勾、粒子和 ＋ 默认跟随文字颜色，也可以在 **桌面小组件 → 常规 → 提醒事项** 选择勾选色。

### 天气

<img align="right" src="docs/images/weather.png" width="340" alt="横向天气卡片，显示城市、温度和六小时预报。">

单击天气卡片选择城市。横向卡片按当地时间显示逐时预报，跨过午夜会标注「明日」。右键可以更换城市、手动刷新或查看 [Open-Meteo](https://open-meteo.com/) 数据来源。

<br clear="right">

*以上图片均来自 Windows 11 实际窗口。日历和天气使用示例数据。*

## 跟着网易云听歌

<img align="right" src="docs/images/music.png" width="360" alt="网易云音乐卡片实拍。左上角是专辑封面，当前句逐字高亮，下方显示下一句和播放控制。">

在网易云音乐 Windows 客户端播放一首歌，打开 **设置 → 桌面小组件 → 常规 → 网易云音乐**。如果一直显示「等待播放」，请检查播放器的系统媒体控件设置。无需另开歌词程序。

- **本地歌词**　单击歌词区域，选择「选择本地歌词…」，这首歌下次会自动关联。也可以把 `歌手 - 歌名.yrc` 或 `歌名.lrc` 放在数据目录或 EXE 旁的 `lyrics` 文件夹。两种文件名都支持两种后缀。
- **在线歌词**　默认关闭。打开后，缺少本地歌词时才向网易云匹配。带逐字时间戳时按字高亮，普通 LRC 按行切换。
- **音量条**　右上角的五根短条随网易云的输出峰值起伏，自动适应最近一段的音量。暂停或静音时回落。
- **播放进度**　底部显示已播放时间和总时长。总时长优先来自播放器，也可以从已匹配的歌曲或本地歌词的 `[length:mm:ss]` 标签取得。没有总时长时只显示空轨道和已播放时间。
- **校准时间**　如果播放器没有提供准确进度，中途接入或拖动进度后可能出现偏差。单击歌词，选择「选择正在唱的一句」对齐。估算时的修正会在切歌或恢复可靠进度后清除。

<br clear="right">

*音乐卡片为 Windows 实际窗口截图，演示歌曲、歌词和封面来自项目的静音测试播放器。*

## 壁纸与玻璃

在 **设置 → 外观 → 统一材质** 拖动滑块，程序坞和所有小组件会一起变化。0% 对应清透，50% 对应均衡，100% 对应厚晶。新安装默认使用厚晶，升级会沿用已有选择。按住预览时钟可以查看按压效果。

使用 Wallpaper Engine 时，如果能单独读取壁纸层，玻璃会跟随画面变化。

| 动态壁纸模式 | 适合的场景 |
| --- | --- |
| 自动 | 壁纸在动时跟随更新，静止时降低检查频率 |
| 节能 | 使用电池时，以较低频率跟随动态壁纸 |
| 静态 | 停止连续采样，通过换图通知或「刷新壁纸」更新 |

应用不采集整块屏幕。无法安全读取背景或关闭系统透明效果时，使用简化材质。

## 数据与隐私

- **本地数据**　布局、特殊日期、待办和设置保存在 `%LOCALAPPDATA%\LumaTiles`。从 LumaDock 升级时，如果已有旧目录且新目录尚未创建，会继续使用 `%LOCALAPPDATA%\LumaDock`。
- **歌词关联**　手动选择的歌词文件绝对路径和校准偏移保存在本机的 `corrections.dat` 中。分享配置时请留意文件路径可能包含个人信息。
- **提醒事项**　当前是本地清单，暂不支持定时通知和跨设备同步。
- **音乐**　从 Windows 媒体会话读取网易云音乐的曲目信息、封面和播放状态。音量条只读取该播放器的输出峰值，不录音。估算进度时会参考同一信号，持续静音可能被识别为缓冲。开启在线歌词后，缺少本地歌词时会把歌名和歌手发送至 `music.163.com`，用匹配到的曲目 ID 查询歌词。隐藏音乐卡片会停止媒体监听。
- **天气**　手动选城，无需定位权限。搜索时将城市名发送给 [Open-Meteo](https://open-meteo.com/)，查询预报时发送所选城市的坐标。未选城市时不会请求天气数据。

## 从源码构建

使用 Visual Studio 的「使用 C++ 的桌面开发」工具集、Windows SDK 10.0.26100 或更新版本、CMake 3.24+ 和 Ninja。在项目根目录运行以下命令。

```powershell
.\build-widgets.cmd
```

脚本会编译 x64 Release、运行测试，并将便携版放入 `artifacts\LumaTiles-v0.1.0-win-x64`。如需生成安装版，请参阅[安装包构建说明](installer/BUILD.md)。应用使用 C++20、Direct3D 11 和 HLSL。`LumaLab` 是独立的光学调试工具。

项目已包含[多尺寸 Windows 图标](src/LumaTiles.ico)。更新[透明底原图](docs/images/LumaTiles.png)后，可在 Windows 上运行 `.\tools\build-icon.ps1` 重新生成图标。

## 授权与致谢

项目代码采用 [MIT License](LICENSE)。液态玻璃基于 [liquid-glass-skill](https://github.com/SanctuS-awa/liquid-glass-skill)，保留[原始授权](third_party/liquid-glass-fidelity.LICENSE)。

天气预报来自 [Open-Meteo](https://open-meteo.com/en/docs)，地名数据来自 [GeoNames](https://www.geonames.org/)。天气数据按 [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/) 署名。使用天气服务时请遵循 [Open-Meteo 服务条款](https://open-meteo.com/en/terms)。
