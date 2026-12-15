# LumaTiles

**Windows 11 上的液态玻璃桌面小组件**

<img align="right" src="docs/images/desktop.png" width="348" alt="Windows 11 桌面实拍。白色花朵和绿叶透过时钟、日历、提醒事项和天气卡片，花枝在玻璃边缘折射。">

看时间、翻日历、勾掉待办，出门前再看一眼天气。四张卡片都能在桌面上直接操作，也可以只留下你常用的那几张。

桌面壁纸透过玻璃，在卡片边缘微微弯折。按住一角，高光跟着指针移动，松开后轻轻回弹。文字和表盘刻度单独绘制，保持清晰。

## 四张卡片

**时钟**<br>
单击切换指针表盘和 24 小时数字时钟。

**日历**<br>
用滚轮翻月，单击月份回到本月。

**提醒事项**<br>
点 ＋ 记下一件事，单击勾选，右键编辑或删除。清单保存在本机。

**天气**<br>
选定城市后，查看当地气温、今日高低温和接下来六小时的逐时预报。

<br clear="right">

*图为 Windows 11 桌面实拍，仅截取小组件所在区域。待办和天气使用示例数据。*

## 开始使用

1. 在 Windows 11 x64 上解压便携包，双击 `LumaTiles.exe`。也可以[从源码构建](#从源码构建)。无需安装或管理员权限。
2. 拖动卡片到喜欢的位置，靠近时会自动对齐。拖动中按 `Esc` 可以撤销。
3. 单击通知区域的 **LumaTiles** 图标，打开 **桌面小组件**。可以分别开关四张卡片，调整大小和文字颜色，排好后锁定位置。

普通窗口可以盖住卡片。需要看一眼时，在设置里点 **临时显示**，切换到其他应用后，卡片会回到桌面。

**只想要小组件？** 打开 **设置 → 程序坞 → 隐藏程序坞**。靠边和重启都不会让它出现。需要时，右键单击通知区域图标，选择 **显示程序坞**。

## 壁纸与玻璃

在 **外观** 里选「均衡」「清透」或「厚晶」，按住预览时钟就能比较效果。使用 Wallpaper Engine 时，如果能单独读取壁纸层，玻璃会跟随画面变化。

| 动态壁纸模式 | 适合的场景 |
| --- | --- |
| 自动 | 壁纸在动时跟随更新，静止时降低检查频率 |
| 节能 | 使用电池时，以较低频率跟随动态壁纸 |
| 静态 | 停止连续采样，通过换图通知或「刷新壁纸」更新 |

应用不采集整块屏幕。无法安全读取背景或关闭系统透明效果时，使用简化材质。

## 数据与隐私

- **本地数据**　布局、待办和设置保存在 `%LOCALAPPDATA%\LumaTiles`。从 LumaDock 升级时，如果已有旧目录且新目录尚未创建，会继续使用 `%LOCALAPPDATA%\LumaDock`。
- **提醒事项**　当前是本地清单，暂不支持定时通知和跨设备同步。
- **天气**　手动选城，无需定位权限。搜索时将城市名发送给 [Open-Meteo](https://open-meteo.com/)，查询预报时发送所选城市的坐标。未选城市时不会请求天气数据。

## 从源码构建

使用 Visual Studio 的「使用 C++ 的桌面开发」工具集、Windows SDK 10.0.26100 或更新版本、CMake 3.24+ 和 Ninja。在项目根目录运行以下命令。

```powershell
.\build-widgets.cmd
```

脚本会编译 x64 Release、运行测试，并将便携版放入 `artifacts\LumaTiles-v0.3.0-win-x64`。应用使用 C++20、Direct3D 11 和 HLSL。`LumaLab` 是独立的光学调试工具。

## 授权与致谢

项目代码采用 [MIT License](LICENSE)。液态玻璃基于 [liquid-glass-skill](https://github.com/SanctuS-awa/liquid-glass-skill)，保留[原始授权](third_party/liquid-glass-fidelity.LICENSE)。

天气预报来自 [Open-Meteo](https://open-meteo.com/en/docs)，地名数据来自 [GeoNames](https://www.geonames.org/)。天气数据按 [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/) 署名。使用天气服务时请遵循 [Open-Meteo 服务条款](https://open-meteo.com/en/terms)。
