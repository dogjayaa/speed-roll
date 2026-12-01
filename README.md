# speed roll

**简体中文** | [English](README.en.md)

> [!IMPORTANT]
> **首次运行前请注意：当前 Windows 便携版未使用代码签名证书。** 打开时，Microsoft Defender SmartScreen 可能提示“Windows 已保护你的电脑”或显示“未知发布者”。这条提示本身不是病毒检测结果，也不是文件安全的证明。
>
> 请从[本项目的 GitHub Releases](https://github.com/dogjayaa/speed-roll/releases) 下载，并按下方的[文件校验步骤](#文件校验)核对 SHA-256。**如果哈希不一致，或 Defender 明确报告检测到威胁，请不要运行，也不要关闭系统防护。**

### 罗技master和anywhere系列鼠标的电磁滚轮拥有无与伦比的办公体验.
### 无奈经过多代升级,罗技依旧将该鼠标的回报率设定在125hz,在高刷屏幕大量普及的现状,125hz回报率会让某部分敏感的人群感到不适.
### 为此,该程序尽量模拟了电磁滚轮的特性,为高性能鼠标(1000hz回报率)提供类似的办公体验和效率.

speed roll 是一个纯原生 C++17 / Win32 API 编写的轻量级 Windows 鼠标滚轮增强工具。它用低层鼠标钩子实现滚轮变速、侧键复用、无焦点 Toast 和系统托盘黑名单，不依赖任何第三方 DLL。

![滚动调校：手感预设、数值步进与实时加速曲线](preview-tuning.png)

![通用设置：系统行为与排除的应用](preview-general.png)

## 运行

从 1.0.6 开始，首次启动默认跟随 Windows 显示语言（中文系统用简体中文，其余用英文）。在设置窗口顶部点击 **English / 简体中文** 即时切换；语言选择立即保存，未应用的滚轮参数不会丢失。

- 双击 `speed roll.exe`：静默启动到系统托盘，不显示主窗口。
- 托盘图标悬停：查看当前模式/状态。
- 托盘图标双击：打开参数设置。
- 托盘图标右键：打开动态菜单。

## 文件校验

1. 在下载的 EXE 所在文件夹打开 PowerShell。以 v1.0.6 为例：

   ```powershell
   Get-FileHash -Algorithm SHA256 -LiteralPath '.\speed-roll-1.0.6-win64.exe'
   ```

2. 将输出的 `Hash` 与**同一版本**发布说明中的 `EXE SHA-256` 逐位对比，大小写不影响结果。如果下载的是 ZIP，先解压，把命令中的文件名换成 `speed roll.exe`；不要拿 ZIP 的哈希和 EXE 的哈希比较。
3. 只有在来源可信、哈希一致，且看到的只是 SmartScreen“无法识别的应用”提示时，才考虑选择“更多信息”→“仍要运行”。如果单位设备不提供该选项，请联系管理员。

代码签名用于验证发布者身份，但即使用了 OV 或 EV 证书，也不能保证新版本首次运行时没有信誉提示。详见[微软的 SmartScreen 信誉说明](https://learn.microsoft.com/windows/apps/package-and-deploy/smartscreen-reputation)。

## 界面

- **滚动调校**：轻柔、标准、迅捷三个预设只改变竖向加速参数。五项数值都可以直接输入或用加减按钮调节。曲线随草稿变化，横轴是单格耗时，纵轴是滚动倍率。
- **通用设置**：集中管理缩放保护、登录时启动和排除的应用。切页保留草稿；点击“保存并应用”才写入，取消放弃本次编辑。
- 右上角显示当前模式，点击可立即切换；全局禁用时显示已暂停。底部始终可见保存、取消与恢复默认值。

## 双模式

- **普通模式**：完全原生的 1:1 滚轮。不拦截、不注入、不加速，无论滚多快都保持单格滚动。
- **极速模式（开机默认启用）**：以 120 个滚轮单位为一格；速度按每格耗时计算，不把高精度滚轮的每条小额消息都算作一格。
  - 出现慢滚或反向时，累计距离和余数清零，当前事件保持原生距离。
  - 连续同向快滚的距离达到 `MinFastTicks` 后，才按 `MaxMultiplier` / `CurvePower` 曲线补发额外滚动。
  - 默认 `MinFastTicks=3`：从静止起步的首格以 1x 重置计数，随后连续同向快滚计数达到 3，即从第 4 个滚轮格开始加速；日常慢滚仍然保持 1x。
- 按住 `Ctrl` 或 `Alt` 时，极速模式也强制恢复 1x，避免缩放失控。

## 快捷操作

| 操作 | 功能 |
| --- | --- |
| 前进键 + 后退键同时按下 | 切换普通 / 极速模式 |
| 按住前进键 + 滚轮向上 / 向下 | 直达顶部（左 Ctrl+Home）/ 底部（左 Ctrl+End），250 ms 防连发冷却 |
| 按住后退键 + 滚轮 | 横向滚动，方向与 Windows 习惯一致，倍率可配置 |
| 单独按前进键 / 后退键 | 原样补发前进 / 后退，保留浏览器和资源管理器行为 |

## 配置

便携版在 EXE 同目录读写 `config.ini`；MSIX 版使用 `%LOCALAPPDATA%\Packages\<包系列名>\LocalState\config.ini`。`Language` 可设为 `zh-CN` 或 `en`，删除该键后重新启动即可恢复跟随系统。

```ini
[speed roll]
FastThreshold=100.000000
MinFastTicks=3
MaxMultiplier=8.000000
CurvePower=1.800000
HorizontalMultiplier=1.000000
PreventZoomOverrun=1
GlobalDisabled=0
DisabledProcesses=
```

| 键 | 默认值 | 范围 | 说明 |
| --- | --- | --- | --- |
| `FastThreshold` | `100.0` | 1 ~ 5000 | 单格快滚时间阈值（毫秒）；实际快滚不触发时可适当调大 |
| `MinFastTicks` | `3` | 1 ~ 24 | 触发加速所需的连续快滚计数 |
| `MaxMultiplier` | `8.0` | 1 ~ 100 | 曲线最大倍率 |
| `CurvePower` | `1.8` | 0.1 ~ 10 | 加速曲线陡峭度 |
| `HorizontalMultiplier` | `1.0` | 0.1 ~ 20 | 按住后退键时的横向滚动倍率；如 0.5× 时同向滚两格，横向走一格 |

`DisabledProcesses` 使用分号分隔的进程名（不需要 `.exe`，不区分大小写）。设置窗口中的多行文本框每行填一个进程名即可。

“恢复默认值”重置数值、防缩放选项和排除列表，不改语言或开机自启；点“保存并应用”后才写入这些滚轮设置。便携版通过当前用户的 `Run` 注册表项管理自启。MSIX 版不写该注册表项：在“通用设置 → 管理 Windows 启动应用”中通过系统设置管理。

## 构建

要求 64 位 MinGW-w64（UCRT 或 MSVCRT 均可）或 MSVC。工作区构建脚本默认使用 MinGW：

```powershell
powershell -ExecutionPolicy Bypass -File .\build.ps1
```

脚本会先用 `windres` 把 `speed-roll.rc` 编译成资源对象（图标 + 版本信息），再编译、strip，并同时发布一份到同级的 `speed-roll-runtime\speed roll.exe`。也可以直接指定编译器：

```powershell
.\build.ps1 -Compiler C:\path\to\g++.exe -Strip C:\path\to\strip.exe
```

等价的 MinGW 命令：

```text
windres --codepage=65001 -O coff -I . -i speed-roll.rc -o build\speed-roll.res
g++ -std=c++17 -Os -s -mwindows -municode -static -static-libgcc -static-libstdc++ ^
    -ffunction-sections -fdata-sections -Wl,--gc-sections ^
    -o "speed roll.exe" main.cpp build\speed-roll.res ^
    -luser32 -lshell32 -lgdi32 -limm32 -ladvapi32 -lpsapi -lcomctl32 -lole32 -luuid
```

`speed roll.ico` 包含 16/20/24/32/40/48/64/128/256 多档尺寸（小尺寸 DIB，大尺寸 PNG），因此资源管理器、任务栏、托盘和标题栏都能取到原生尺寸，不必缩放 64 px 位图。

## 回归测试

在仓库根目录用 MinGW-w64 运行。测试直接调用滚轮处理函数和投递线程，使用模拟窗口、按键和输入出口，不安装全局钩子，不会滚动桌面。

```powershell
.\tests\run.ps1
```

## MSIX 打包

需要 64 位 MinGW-w64 和 Windows SDK 的 `MakeAppx.exe`。在仓库根目录运行：

```powershell
.\packaging\build-msix.ps1
```

如果工具未加入 PATH 且未安装到 SDK 默认目录，传 `-MakeAppx '工具的完整路径'`。脚本构建 x64 EXE、生成图标、打包、再解包比对文件哈希。默认输出位于 `build\msix\`，文件名含 `local-preview`；它使用测试标识，**未签名、未上架，不是给普通用户双击安装的商店版**。

正式提交前，在 Partner Center 为应用保留名称，并从“产品标识”复制以下三项。用实际值替换示例，重建 `store.msix` 后上传审核：

```powershell
.\packaging\build-msix.ps1 -IdentityName '<Package/Identity/Name>' -Publisher '<Package/Identity/Publisher>' -PublisherDisplayName '<Package/Properties/PublisherDisplayName>'
```

包声明 `runFullTrust`，审核备注应说明：这是在当前用户会话运行的 Win32 托盘应用，使用鼠标钩子和模拟输入实现滚轮加速；双击托盘图标打开设置。正式提交前还应在有包身份的安装环境实测配置保存、开机启动和滚轮。商店审核与签名不由此脚本完成。

## 实现要点

- 竖向加速始终放行硬件的原始滚动，只把额外距离累计为整格补发。横滚单独累计余数。黑名单仍按前台进程判定。
- 每批待发送滚动绑定前台窗口和当前状态；投递线程每格检查窗口、状态以及启用防缩放时的 Ctrl/Alt。切窗、切模式、修改禁用状态或改变滚动方向时丢弃旧批次，不再突发补齐。待发送上限仍为 64 格；目标间隔 5 ms，实际间隔取决于系统调度。
- 进程名走 `PID -> 名称` 缓存（上限 512 条，超限清空），前台进程由 `SetWinEventHook(EVENT_SYSTEM_FOREGROUND)` 事件更新；进程以 `HIGH_PRIORITY_CLASS` 运行，通过 `SetProcessInformation(ProcessPowerThrottling)` 关闭 Win11 的 EcoQoS 执行节流，钩子线程为 `THREAD_PRIORITY_HIGHEST`。
- 应用图标由 `speed-roll.rc` 以资源 ID `IDI_APP_ICON`（101）嵌入，启动时用 `LoadImageW` 按 `SM_CXICON` / `SM_CXSMICON` 取对应尺寸；托盘使用小图标，窗口类同时设置 `hIcon` 和 `hIconSm`。资源缺失时才回退到 `CreateAppIcon()` 运行时绘制的 64 px 图标。
- `WH_MOUSE_LL` 全局钩子；垂直滚轮、水平滚轮和侧键补发全部通过 `SendInput(INPUT_MOUSE)` 注入（不再使用 `mouse_event`），所有模拟输入在 `dwExtraInfo` 中携带 `0x57414343`，钩子检测到后直接放行，避免自触发死循环。
- 可选诊断：在 `config.ini` 所在目录放置 `diagnostics.on` 后，会把滚轮投递延迟、回调耗时按 5 秒聚合写入同目录的 `diagnostics.log`。
- 模拟鼠标事件不在钩子回调内同步调用，而是写入无锁单生产者/单消费者队列，由独立的高优先级注入线程执行 `SendInput`，避免低层钩子重入和同线程注入把输入队列堵住（实测加速压力下投递延迟从 20–300 ms 降到 ≤1 ms）。
- 普通模式下未使用侧键的滚动原生放行。
- 前进键 + 滚轮使用缓存的前台顶层窗口，在独立异步线程中用 `keybd_event` 分步发送 `VK_LCONTROL` + `VK_HOME`/`VK_END`，每步间隔 15 ms。
- `Home`/`End` 的按下与抬起均带 `KEYEVENTF_EXTENDEDKEY` 和 `MapVirtualKeyW` 扫描码，避免被办公软件误判为小键盘键；`VK_LCONTROL` 最后一定会释放。
- `QueryPerformanceCounter` 计算滚轮间隔；反转、慢滚、停顿或 `Ctrl`/`Alt` 防缩放保护都会清空余数和快滚计数。
- 托盘右键菜单在每次弹出时动态重建，并根据 `lastActiveProcessName`、全局禁用状态和黑名单状态设置勾选项。
- `SetProcessDPIAware()` 适配高分屏；设置窗口和 Toast 均按系统 DPI 缩放。

## 已验证环境

- Windows 11 x64
- MinGW-W64 GCC 16.2.0 (UCRT, POSIX, SEH)
- 可执行文件的实际字节数由构建脚本输出。
- 仅依赖 Windows 系统 DLL；无 libgcc / libstdc++ / winpthread 导入。
- 私有工作集：空闲约 0.12 MB，设置窗口打开约 0.73 MB；私有提交约 1.65–1.94 MB。
