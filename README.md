# WirelessBatteryBar

超低占用的 Windows 11 原生无线设备电量任务栏插件。单文件便携版（约 650 KB），纯原生 C++20 Win32 + Direct2D/DirectWrite 编写，无需安装 .NET 或任何额外运行库，不注入 `explorer.exe`，可与 TranslucentTB 等任务栏透明工具和平共存。

> 前往 **[Releases](https://github.com/lorcinv/WirelessBatteryBar/releases/latest)** 下载单文件 `WirelessBatteryBar.exe`，双击即可使用。

## 界面预览

**任务栏电量条**（默认锚定左下角天气按钮右侧，纯净透明或轻磨砂底板一键切换）：

![任务栏透明样式](docs/images/preview_taskbar_transparent.png)

![任务栏轻磨砂底板样式](docs/images/preview_taskbar_backdrop.png)

**点击展开小窗**（Windows 11 圆角亚克力毛玻璃，浅色 / 快捷设置 / 深色主题）：

<table>
  <tr>
    <td align="center"><img src="docs/images/preview_flyout_light.png" width="280" alt="浅色小窗" /><br />浅色毛玻璃</td>
    <td align="center"><img src="docs/images/preview_flyout_settings.png" width="280" alt="展开快捷设置" /><br />快捷设置抽屉</td>
    <td align="center"><img src="docs/images/preview_flyout_dark.png" width="280" alt="深色小窗" /><br />深色毛玻璃</td>
  </tr>
</table>

## 主要特性

- **极致低占用**：独立原生 Win32 进程，静态链接运行库，零外置依赖。桌面常驻实测 Private Working Set 约 **5.9 MiB**、空闲 CPU 约 **0.01%**，关闭小窗立即释放绘图缓冲。
- **任务栏智能避让**：默认贴近任务栏左下角天气按钮右侧，后台通过 UI Automation 自动避开系统按钮与第三方任务栏控件，也支持切换到「托盘左侧」及像素级 X 轴微调；全屏游戏/视频自动隐藏。
- **清晰三要素展示**：每个在线设备横向展示「定制 SVG 矢量设备图标 + 圆角胶囊电量条 + 百分比/充电状态」，15 枚定制矢量图标（`assets/icons/*.svg`）全部内嵌进单文件 EXE。
- **原生质感悬浮小窗**：点击任务栏条或托盘图标弹出并激活圆角亚克力小窗（优先使用 `ACCENT_ENABLE_ACRYLICBLURBEHIND` 搭配 `DWMWCP_ROUND` 圆角与柔和 1px 描边），切到其他软件或按 `Esc` 立即收起，杜绝残留错位；支持设备重命名、单设备任务栏显隐切换、240ms Fluent 悬浮提示与流畅旋转刷新反馈。
- **低电量 Windows 弹窗提醒**：在线且未充电的显示设备电量低于阈值（默认 `< 10%`，支持 `5% / 10% / 15% / 20%`）时发送 Windows 原生通知，带滞回防刷屏（充至阈值 +5%、进入充电或断连重连后重置），设置内支持一键测试弹窗。
- **可调检测频率与实时事件**：默认每 **30 秒** 自动轮询（支持 `15 / 30 / 60 / 120 秒`），USB/蓝牙热插拔与 XP-Pen ACK05 电量包实时触发更新。
- **XP-Pen ACK05 充电虚高修正**：针对 ACK05 充电时端电压抬升（固件上报 `80% / 99% / 100%` 且充电位仍为 `1`）的特性，充电中保持显示「充电中」并记住充前电量（`2.4G · 充电中（充前 60%）`），待充满断流或拔线后立刻恢复精确百分比。

## 支持的无线设备协议

| 连接方式 | 协议 / 读取来源 |
| --- | --- |
| 蓝牙 / BLE | Windows Bluetooth PnP（`DEVPKEY_Bluetooth_Battery`）、BLE GATT Battery Service（`0x180F / 0x2A19`），自动合并同名离线缓存 |
| 2.4G 无线外设 | ATK / VXE / MADLIONS BITMOUSE（如 `373B:1216`）、CompX Report-8、Logitech HID++ 2.0、Razer Feature Report、已知 Rongyuan 接收器、AULA BY |
| XP-Pen ACK05 | `28BD:0202`（`FF0A:0001`）纯只读共享 OVERLAPPED 被动监听 `02 F2 01` 电量/充电包与 `02 F8 02` 唤醒/休眠事件，与官方数位板驱动和平共存 |
| 无线手柄 | Windows.Gaming.Input（`RawGameController`）与 XInput（`XInputGetBatteryInformation`） |
| 通用 HID 电池 | Windows HID Battery IOCTL（严格过滤系统自带电池与 UPS） |

> 注：无公开电量协议的通用 2.4G 键盘接收器不会被盲目发送未知写指令；配置文件与别名保存在 `%LOCALAPPDATA%\WirelessBatteryBar\config.json`，挪动便携版 EXE 位置不会丢失配置（如已开启开机自启，挪动位置后取消再勾选一次即可更新启动路径）。

## 从源码构建

环境要求：Windows 10/11 x64、Visual Studio C++ Build Tools (MSVC x64 + Windows SDK)、CMake 3.24+、Ninja。

```powershell
# 一键编译 Release x64、运行全部 143 项单元断言并输出单文件便携程序到 dist\WirelessBatteryBar\
powershell.exe -NoProfile -ExecutionPolicy Bypass -File .\build.ps1
```

命令行诊断与预览导出：

```powershell
# 探测本机无线设备与接收器诊断信息
.\dist\WirelessBatteryBar\WirelessBatteryBar.exe --probe

# 使用与实际窗口共用的 Direct2D 管线导出 5 张 192 DPI 预览图
.\dist\WirelessBatteryBar\WirelessBatteryBar.exe --render-preview verification

# 采样 40 秒常驻内存与空闲 CPU 指标
.\dist\WirelessBatteryBar\WirelessBatteryBar.exe --measure verification\metrics.txt
```

## 开源参考与致谢

协议研究与任务栏适配参考了以下优秀开源项目与文档：
- [ferloom/Wireless-Device-Battery-Monitor (BatteryHub)](https://github.com/ferloom/Wireless-Device-Battery-Monitor)
- [HeyOkay/HaloBattery](https://github.com/HeyOkay/HaloBattery)
- [ZGMFX01A/Wireless-Device-Battery-Monitor](https://github.com/ZGMFX01A/Wireless-Device-Battery-Monitor)
- [jorjanion/BatteryDock](https://github.com/jorjanion/BatteryDock)
- Linux Kernel `drivers/hid/bpf/progs/XPPen__ACK05.bpf.c`
- [Microsoft BLE GATT Documentation](https://learn.microsoft.com/windows/apps/develop/devices-sensors/gatt-client)

## License

[MIT](LICENSE)
