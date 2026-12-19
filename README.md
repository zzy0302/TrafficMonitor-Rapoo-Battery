# TrafficMonitor 雷柏鼠标电量插件 (Rapoo Battery Plugin)

在 Windows 任务栏 **TrafficMonitor** 中显示雷柏（Rapoo）VT 二代/三代无线鼠标剩余电量的原生 x64 插件。

- **零写入安全**：纯只读被动监听 HID 状态通道（不发送任何写命令，跳过 `MI_02` 固件升级口），免装官方驱动、不唤醒休眠鼠标、空闲 0% CPU。
- **低频省电**：任务栏默认每 **120 秒** 刷新一次，插拔充电线即时更新（充电显示 `XX %+`），断电/重启保留本地缓存。
- **轻量化**：单文件 ~20 KB 原生 x64 DLL，零外部运行库依赖；悬停可查看 2.4G 信号强度（dBm）与当前 DPI。

## 效果预览

**任务栏显示**

![任务栏显示效果](docs/taskbar.png)

**插件选项与连接详情**

<p>
  <img src="docs/options.png" alt="选项设置" height="190" />
  <img src="docs/details.png" alt="连接详情" height="190" />
</p>

## 安装使用

1. 在 [Releases](https://github.com/zzy0302/TrafficMonitor-Rapoo-Battery/releases) 下载 `RapooBattery.dll`（仅支持 64 位 TrafficMonitor，实测 V1.86 x64）。
2. 将 `RapooBattery.dll` 放入 `TrafficMonitor\plugins\` 目录并重启 TrafficMonitor。
3. 右键任务栏 TrafficMonitor → **显示设置** → 勾选 **雷柏鼠标电量**。

右键插件菜单支持 **立即刷新鼠标电量** 和 **查看雷柏鼠标连接详情**（含 USB PID、DPI、信号强度、状态码）。

## 配置

可在 **选项设置 → 常规设置 → 插件管理 → 选项** 中直接修改刷新间隔（范围 `5`–`3600` 秒，默认 `120` 秒），也可手动编辑配置目录下的 `RapooBattery.ini`：

```ini
[settings]
refresh_seconds=120
```

## 适配型号

**已实机验证**：**雷柏 VT3S V2**（`24AE:1464` / `24AE:4664`）。

**协议通用支持**：所有基于雷柏 A-Hub `VT_nrf54L`（nRF54L / nRF54H / nRF54LM）方案、使用 `VID 0x24AE` + `UsagePage 0xFF00 / Usage 0x0002` + Report `0x07` 的 2.4G 接收器或 USB 有线型号，覆盖以下系列（含 V2 / PRO V2 / MAX / MAX V2 / MAX MASTER / Air MAX / GEN-3）：

| 系列 | 型号 |
| --- | --- |
| **VT0** | VT0 / VT0 MAX / VT0 MAX MASTER / VT0 Air MAX |
| **VT1** | VT1 / VT1 MAX / VT1S V2 / VT1S MAX V2 |
| **VT2** | VT2 / VT2 V2 / VT2 MAX / VT2 MAX V2 / VT2 MAX MASTER V2 / VT2 Air MAX V2 / VT2 MAX GEN-3 / VT2K MAX / VT2S V2 / VT2S MAX V2 / VT2S MAX MASTER V2 / VT2S Air MAX V2 |
| **VT3** | VT3 / VT3 V2 / VT3 PRO V2 / VT3 MAX / VT3 MAX V2 / VT3 MAX MASTER V2 / VT3 Air MAX V2 / VT3 MAX GEN-3 / **VT3S / VT3S V2** / VT3S PRO V2 / VT3S MAX / VT3S MAX V2 / VT3S MAX MASTER / VT3S MAX MASTER V2 / VT3S Air Max / VT3S Air MAX V2 |
| **VT4** | VT4 V2 / VT4 MAX V2 / VT4 MAX MASTER V2 / VT4 Air MAX V2 |
| **VT6** | VT6 / VT6 MAX |
| **VT7** | VT7 / VT7 V2 / VT7 PRO V2 / VT7 MAX / VT7 MAX V2 / VT7 MAX MASTER V2 / VT7 Air MAX V2 / VT7 MAX GEN-3 / VT7S V2 / VT7S PRO V2 / VT7S MAX V2 / VT7S MAX MASTER V2 / VT7S Air MAX V2 |
| **VT8** | VT8 V2 / VT8 MAX V2 / VT8 MAX MASTER V2 / VT8 Air MAX V2 |
| **VT9** | VT9 / VT9 V2 / VT9 PRO V2 / VT9 MAX / VT9 MAX V2 / VT9 MAX MASTER V2 / VT9 Air MAX V2 / VT9S V2 / VT9S PRO V2 / VT9S MAX V2 / VT9S MAX MASTER V2 / VT9S Air MAX V2 |

**不支持**：
- 初代老款 VT 系列（如初代 VT9Pro / VT9Air / VT3Pro / VT1Pro 等非 `VT_nrf54L` 方案，使用 Report `0xBB` 或不同 HID 接口）
- 蓝牙直连模式（需使用 2.4G 接收器或 USB 有线连接）
- P5 Plus 充电底座（`24AE:4827`，插件已自动排除）

## 常见问题

- **刚启用显示 `-- %`**：插件不主动唤醒鼠标，移动鼠标几秒即可收到首次上报。
- **电量长时间停在 `100 %`**：
  - 正常现象：nRF54L 方案满电电压平台较长，1000Hz 下前 5%–10% 往往持续显示 100%。
  - 异常状态：若右键「查看连接详情」显示 `电池状态码: 0 (未就绪)`，说明鼠标固件电量状态机卡住，将底部开关拨至 OFF 等 5 秒再开（或插拔一次充电线）即可恢复。

## 自行编译

支持 MinGW-w64 / MSYS2 x64 GCC 或 MSVC x64（Visual Studio Developer Prompt）：

```powershell
.\build.ps1
```

产物输出在 `dist\RapooBattery.dll`。

## 协议简述

仅被动 `ReadFile` 读取 `VID 0x24AE` 下 `UsagePage 0xFF00 / Usage 0x0002` 的 Report `0x07`（19 字节）：
- `byte[3..6]`：X/Y DPI（uint16 LE）
- `byte[7]`：电池状态（`0` 无效占位，`1` 放电，`2/3` 充电）
- `byte[8]`：电量百分比（`0–100`）
- `byte[18]`：bit7 为 2.4G 连接标志，bits0–6 为信号强度（-dBm）

## Keywords

TrafficMonitor plugin, Rapoo mouse battery, 雷柏鼠标电量, TrafficMonitor 鼠标电量插件, 任务栏显示鼠标电量, 雷柏 VT3S V2, VT3, VT1, VT2, VT7, VT9, nRF54L, VT_nrf54L, Windows taskbar mouse battery monitor, HID battery plugin
