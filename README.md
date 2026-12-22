# FluidCursor

[![Build Windows x64](https://github.com/lyfiiu/FluidCursor/actions/workflows/build.yml/badge.svg)](https://github.com/lyfiiu/FluidCursor/actions/workflows/build.yml)
[![Release](https://img.shields.io/github/v/release/lyfiiu/FluidCursor)](https://github.com/lyfiiu/FluidCursor/releases/latest)
[![License: MIT](https://img.shields.io/badge/License-MIT-blue.svg)](LICENSE)

轻量、极致丝滑的 Windows 动态变形指针与流光拖尾桌面工具 — **快速移动时箭头顺滑融进流线拖尾，停下来再自然舒展恢复为箭头**。

A lightweight, GPU-accelerated Windows desktop cursor overlay built with native **C++20 + Direct3D 11 + DirectComposition + HLSL 2D SDF**. Your rounded dart pointer seamlessly melts into a sleek tapered comet trail during fast motion and smoothly blooms back into a crisp arrow when you stop.

![FluidCursor Morph & Theme Preview](preview.png)

> 预览图由内置 GPU 着色器在 4K 150% DPI 下直接渲染生成：依次展示 **极简雾白 × Skydive 圆角箭头 × 彗星流光**、**冰蓝清透 × 经典带柄箭头 × 霓虹丝带**、**自定义 HEX 霓虹粉 × osu! 圆环准星 × 光点尾迹**、**墨曜暗灰 × 极简光点** 的速度变形全过程。

![FluidCursor Multi-Shape & Custom Style Showcase](shapes_preview.png)

> 全套 9 种统一美学 2D SDF 指针形态、跨形态连续距离场过渡，以及 4 种自定义指针样式（Skydive / Classic / osu! / Dot）与自定义 HEX 配色实渲预览。

---

## 核心特性 / Highlights

- **统一 SDF 液态变形融合（支持全 9 种常用系统指针形态）**：
  - 完整适配 **标准箭头、小手、文字输入竖线（I-Beam）、四向窗口拉伸箭头（`↔` / `↕` / `↖↘` / `↗↙`）、精密十字准星、四向移动箭头**，视觉材质、圆角与柔和投影浑然一体；非标准应用自定义光标（如画笔、特殊游戏准星）自动保留原生显示。
  - **跨形态丝滑过渡**：不同形态切换时在 2D 距离场中连续液态形变（带 145ms 三次缓动与中途折返无跳变倒带）；窗口边缘滑向四角时，双向拉伸箭头直接沿最短角顺滑旋转对准。
  - **斜边/质心液态变形 & 实时方向跟随**：低速精确定位或未开始变形前零尾迹、热区 1:1 锁死尖端；移动时箭头自动顺滑旋转**实时指向移动方向**，停下后优雅回正；高速甩动时箭头前端与底座同时向**斜边视觉质心**柔和收拢成泪滴再融入彗星拖尾，告别正常速度下的底座闪消感；停下恢复时按轨迹**顺/逆时针弧线方向**顺应手腕惯性旋正。
- **原生图形设置面板、深度自定义与静止自动隐藏**：
  - **双击托盘打开设置面板**：纯原生 Win32 DPI 自适应图形窗口，内置实时预览滑块与系统调色盘，所见即所得，无需手改 JSON（同时仍支持 `config.json` 实时热加载）。
  - **4 种指针样式**：`skydive`（圆角无柄箭头）、`classic`（经典带柄锐角箭头）、`osu`（osu! 风格圆环准星）、`dot`（极简悬浮光点）。
  - **4 种拖尾风格**：`comet`（液态彗星流光）、`neon`（霓虹辉光丝带）、`beads`（osu! 光点尾迹）、`minimal`（极细轻盈丝线）。
  - **自定义 HEX 配色**：在设置面板直接点击调色盘，或在 `config.json` 中自由配置 `customColor` / `customAccent` / `customTrailColor`。
  - **平滑静止自动隐藏（替代 AutoHideMouse）**：可选开启 1 ~ 30 秒无操作平滑渐隐，一动鼠标微秒级渐显恢复，隐藏期间 0% CPU / 0% GPU。
- **原生极致性能（针对低配显卡 / 核显深度优化）**：
  - 纯 **C++20 静态编译单文件（~436 KB）**，无 Electron、无 .NET GC 停顿、零第三方运行库依赖。
  - **低配显卡零积压渲染管线**：`FLIP_SEQUENTIAL` + `ClearView` 脏矩形局部清理 + `Present1` 局部合成 + 紧贴轨迹的**方向包围盒（OBB，斜向滑动减少 60%+ 无效像素着色）** + `SetMaximumFrameLatency(1)` 可等待帧背压，彻底消除低端显卡/核显“延迟后突然加速”和掉帧卡顿。
  - **窗口线程与 GPU 渲染线程彻底解耦** + **多显示器原生刷新率高精度定时同步** + `Per-Monitor DPI V2` 自动适配 + **静止 0% CPU 自动休眠**。
- **日常安全与防丢光标机制**：
  - 通过 `GetWindowBand` 零延迟识别 Windows 10/11 高 Band 系统界面（快速设置控制栏、任务栏、开始菜单、打开方式 `OpenWith.exe`、输入法选字框、管理员提权安装程序、无响应窗口、系统转圈等待光标、UAC 安全桌面）及全屏游戏/视频并安全退让；普通桌面右键菜单（`#32768`）自动轻提置顶保持连贯丝滑。
  - **可选 UIAccess 置顶安装脚本**：附带 `install_uiaccess.ps1` / `uninstall_uiaccess.ps1`，进阶用户可一键以本机自签名 `uiAccess="true"` 安装至 `Program Files`，合法进入 `ZBID_UIACCESS` 层级直接渲染在任务栏、开始菜单、控制栏与打开方式之上。
  - **内核阻塞守卫进程（`--cursor-guardian`）**：平时 0% CPU 休眠等待，即便被任务管理器强杀也会在 1ms 内自动调用 `SPI_SETCURSORS` 还原全部系统鼠标图标；另附 `restore_cursor.ps1` 一键恢复脚本。

---

## 快速上手 / Quick Start

1. 前往 [Releases](https://github.com/lyfiiu/FluidCursor/releases/latest) 下载 `FluidCursor-win64-portable.zip` 并解压到任意文件夹。
2. 双击运行 `FluidCursor.exe`（无主窗口，启动后出现在右下角系统托盘）。
3. 全局快捷键：**`Ctrl + Alt + M`** 一键暂停 / 恢复效果。
4. **双击右下角托盘图标**即可打开原生图形设置面板（拖动滑块和选色盘实时生效）；**右键托盘图标**可快速切换主题、指针/拖尾样式、自动隐藏与开机自启，也支持编辑 `config.json` 热加载生效。

### 系统要求

- Windows 10 (1803+) / Windows 11 64-bit
- 支持 Direct3D 11 的显卡（支持多显示器与高刷新率）

---

## 配置参数 (`config.json`)

| 参数 | 默认值 | 说明 |
| --- | --- | --- |
| `preset` | `"mist"` | 预设主题：`mist` / `skydive` / `obsidian` / `pure` / `custom`（启用下方自定义 HEX 配色） |
| `cursorStyle` | `"skydive"` | 指针样式：`skydive`（圆角无柄）/ `classic`（经典带柄）/ `osu`（圆环准星）/ `dot`（悬浮光点） |
| `trailStyle` | `"comet"` | 拖尾风格：`comet`（彗星流光）/ `neon`（霓虹丝带）/ `beads`（osu! 光点）/ `minimal`（极细丝线） |
| `arrowSize` | `22.0` | 静止指针逻辑尺寸（DIP，自动按各屏幕 DPI 缩放） |
| `trailWidth` | `10.5` | 拖尾头部直径（DIP） |
| `trailDurationMs` | `175.0` | 拖尾存留时长（毫秒，越小越干脆） |
| `trailOpacity` | `0.42` | 拖尾峰值不透明度（`0.05` ~ `1.0`） |
| `arrowOpacity` | `0.94` | 静止指针不透明度（`0.20` ~ `1.0`） |
| `morphStartSpeed` | `240.0` | 开始变形融入拖尾的速度阈值（逻辑 px/s，低于此值零尾迹） |
| `morphFullSpeed` | `1050.0` | 完全融进拖尾的速度阈值（逻辑 px/s） |
| `morphInMs` | `60.0` | 加速融入拖尾的过渡时间（毫秒） |
| `morphOutMs` | `120.0` | 停下恢复指针的过渡时间（毫秒） |
| `hideSystemArrow` | `true` | 是否接管并隐藏系统原生指针实现融合变形 |
| `pauseInFullscreen` | `true` | 全屏游戏/视频自动暂停 |
| `clickPulse` | `true` | 点击时微缩按压与柔和光环反馈 |
| `followMoveDirection` | `true` | 鼠标移动时箭头实时旋转指向移动方向，停下后平滑回正 |
| `directionalRecovery` | `true` | 根据轨迹顺/逆时针弧线方向启用惯性回正与非对称展翼动效 |
| `glowStrength` | `0.18` | 柔光外晕强度（`0.0` ~ `1.0`） |
| `autoHideDelaySec` | `0.0` | 静止自动隐藏延迟（秒，`0` 为关闭，如 `3.0` 表示无操作 3 秒平滑渐隐） |
| `maxTrailNodes` | `28` | 轨迹样条节点上限（`12` ~ `48`，低配核显可调至 `16`~`20` 进一步降负载） |
| `customColor` | `"#DCE4F0"` | 自定义模式（`preset: "custom"`）指针主体 HEX 颜色 |
| `customAccent` | `"#7EC8FF"` | 自定义模式描边与拖尾光晕 HEX 强调色 |
| `customTrailColor` | `""` | 自定义模式拖尾核心 HEX 颜色（留空自动由主体色与强调色混合） |

---

## 可选：覆盖任务栏与系统浮层（UIAccess 安装模式）

默认绿色便携版以标准桌面权限（`ZBID_DESKTOP`）免安装运行，遇任务栏、开始菜单、控制栏、打开方式等系统高 Band 窗口时会自动平滑退回原生指针。如果你希望 FluidCursor **直接渲染在任务栏和系统界面之上**，可在管理员 PowerShell 中运行附带脚本（仅在本地生成自签名证书并安装至 `C:\Program Files\FluidCursor`，随时可一键卸载还原）：

```powershell
powershell -ExecutionPolicy Bypass -File .\install_uiaccess.ps1
# 卸载与移除本地自签名证书：
powershell -ExecutionPolicy Bypass -File .\uninstall_uiaccess.ps1
```

---

## 从源码编译 / Build from Source

需要 Visual Studio 2022（含「使用 C++ 的桌面开发」工作负载）与 Windows 10/11 SDK：

```powershell
powershell -ExecutionPolicy Bypass -File .\build.ps1
```

编译产物输出到 `build\FluidCursor.exe`。可使用内置离线渲染模式生成 GPU 视觉校验图：

```powershell
.\build\FluidCursor.exe --render-preview preview.png
```

## License

[MIT](LICENSE)
