<p align="center">
  <img src="./assets/readme/hero.svg" width="100%" alt="Vision Flow — 静止是 Vision 光标，快速滑动融成彗星拖尾，点击炸开像素粒子">
</p>

<p align="center">
  <a href="https://github.com/Aafff623/vision-flow/releases/latest"><img alt="Latest release" src="https://img.shields.io/github/v/release/Aafff623/vision-flow?color=7EC8FF"></a>
  <a href="LICENSE"><img alt="MIT License" src="https://img.shields.io/badge/License-MIT-blue.svg"></a>
  <img alt="Windows x64" src="https://img.shields.io/badge/Platform-Windows%20x64-111827">
</p>

**Vision Flow** 是给 Windows 桌面用的轻量光标特效工具：静止时显示白底深蓝描边的 **Vision Cursor**；移动时指针保持默认朝向，快速滑动才融成彗星拖尾；点击时炸开一圈彩色像素粒子。

原生 **C++20 + Direct3D 11 + DirectComposition**，无 Electron、无 .NET 运行时依赖。

## 效果预览

<p align="center">
  <img src="./assets/readme/custom-cursor-showcase.png" width="100%" alt="上排：Vision 自定义光标从静止融成彗星拖尾；下排：点击像素爆破扩散过程">
</p>

> 上排：Vision 自定义光标从静止融成彗星拖尾；下排：点击像素爆破。均由内置 GPU 着色器离线实渲。

<p align="center">
  <img src="./preview.png" width="100%" alt="FluidCursor 主题与拖尾风格实渲预览">
</p>

<p align="center">
  <img src="./shapes_preview.png" width="100%" alt="9 种统一 SDF 指针形态与跨形态过渡实渲预览">
</p>

## 核心特性

- **开箱即用的 Vision 光标**：默认 `cursorStyle: "custom"`，优先读取 exe 同级 `cursors/` 目录中的 9 个 `.cur` 文件；解压完整 Release ZIP 即可获得同款白底深蓝描边光标。
- **只在该变形时才变形**：静止和普通移动时保持默认朝向与清晰轮廓；速度超过阈值后才融进彗星拖尾，停下自然恢复。指针不再随移动方向旋转。
- **点击像素爆破**：按下鼠标时喷出 14 个彩色方块粒子，64 DIP 扩散、500 ms 衰减，带柔和光晕；可独立开关或调整粒子数、扩散范围、时长和彩虹配色。
- **原生设置与托盘控制**：双击托盘图标打开 Win32 设置面板，实时预览主题、光标、拖尾和参数；`Ctrl + Alt + M` 全局暂停 / 恢复；支持开机自启与静止自动隐藏。
- **低负载渲染管线**：`FLIP_SEQUENTIAL` + `Present1` 脏矩形局部更新 + 紧贴轨迹的 OBB + 可等待帧背压 + 渲染线程复用运动快照，静止时不持续占用 CPU。
- **安全退让**：遇到任务栏、开始菜单、输入法候选框、管理员提权窗口、全屏游戏、UAC 安全桌面等场景自动暂停覆盖层，交还系统原生光标；guardian 守护进程在主进程被强杀后恢复系统光标。

## 三个阶段

| 状态 | 表现 |
| --- | --- |
| 静止 / 精确移动 | 显示 `cursors/` 里的 Vision 光标，朝向固定，热区 1:1 对齐 |
| 快速滑动 | 光标融成带柔和光晕的彗星拖尾，方向跟随运动轨迹 |
| 点击 | 指针轻微按压，同时炸开彩色方块像素粒子 |

## 快速开始

1. 前往 [Releases](https://github.com/Aafff623/vision-flow/releases/latest) 下载最新完整 ZIP。
2. 解压到任意目录，**保持 `cursors` 文件夹与 `FluidCursor.exe` 同级**。
3. 双击运行 `FluidCursor.exe`（启动后常驻系统托盘）。
4. 全局快捷键 `Ctrl + Alt + M` 暂停 / 恢复。
5. 双击托盘图标打开设置面板；右键托盘图标可切换主题、指针样式、拖尾样式、点击特效与开机自启。

> 可执行文件未签名，首次运行如出现 SmartScreen 提示，属于 Windows 对未签名程序的常规提醒。

### 系统要求

- Windows 10 (1803+) / Windows 11 64-bit
- 支持 Direct3D 11 的显卡
- 多显示器、高刷新率与 `PerMonitorV2` DPI 缩放

## 光标资源加载顺序

程序按以下顺序查找 9 个光标槽位，任一槽位失败时才进入下一级回退：

1. `FluidCursor.exe` 同级目录的 `cursors/`（Release ZIP 已自带）
2. 当前 Windows 光标方案（`HKCU\Control Panel\Cursors`）
3. `C:\Windows\Cursors\vision cursor white\`
4. 内置 2D SDF 指针样式

想换回自己的系统光标方案，删除 `cursors/` 文件夹即可。

## 配置参数

随包 `config.json` 的关键默认值：

| 参数 | 默认值 | 说明 |
| --- | --- | --- |
| `preset` | `"mist"` | 主题：`mist` / `skydive` / `obsidian` / `pure` / `custom` |
| `cursorStyle` | `"custom"` | 指针：`custom`（位图）/ `skydive` / `classic` / `osu` / `dot` |
| `trailStyle` | `"comet"` | 拖尾：`comet` / `neon` / `beads` / `minimal` |
| `arrowSize` | `22.0` | 静止指针逻辑尺寸（DIP） |
| `trailWidth` | `11.0` | 拖尾头部直径（DIP） |
| `trailDurationMs` | `175.0` | 拖尾存留时间（毫秒） |
| `trailOpacity` | `0.42` | 拖尾峰值不透明度 |
| `arrowOpacity` | `0.94` | 静止指针不透明度 |
| `morphStartSpeed` | `420.0` | 开始融成拖尾的速度阈值（DIP/s） |
| `morphFullSpeed` | `1050.0` | 完全融成拖尾的速度阈值（DIP/s） |
| `morphInMs` | `57.0` | 融进拖尾的过渡时间（毫秒） |
| `morphOutMs` | `100.0` | 停下恢复指针的过渡时间（毫秒） |
| `hideSystemArrow` | `true` | 接管并隐藏系统原生指针 |
| `pauseInFullscreen` | `true` | 全屏游戏 / 视频自动暂停 |
| `clickPulse` | `true` | 点击时的按压与光环反馈 |
| `clickBurst` | `true` | 点击像素爆破开关 |
| `clickBurstSpread` | `64.0` | 像素爆破扩散范围（DIP） |
| `clickBurstDurationMs` | `500.0` | 像素爆破持续时间（毫秒） |
| `clickBurstParticles` | `14` | 每次点击的粒子数（4 ~ 32） |
| `clickBurstRainbow` | `true` | 每颗粒子独立彩虹色 |
| `directionalRecovery` | `true` | 轨迹弧线方向的恢复动效 |
| `glowStrength` | `0.18` | 柔光外晕强度 |
| `autoHideDelaySec` | `0.0` | 静止自动隐藏延迟（0 为关闭） |
| `maxTrailNodes` | `28` | 轨迹样条节点上限（12 ~ 48） |
| `customColor` / `customAccent` | `#DCE4F0` / `#7EC8FF` | `preset: "custom"` 时的主体色与强调色 |

修改 `config.json` 保存后热加载生效；也可以直接在设置面板调整。

## 可选：覆盖任务栏与系统浮层（UIAccess）

便携版以标准桌面权限运行，遇到高 Band 系统界面会自动退回原生指针。若要让 Vision Flow 渲染在任务栏、开始菜单和系统控制栏之上，可在管理员 PowerShell 中运行：

```powershell
powershell -ExecutionPolicy Bypass -File .\install_uiaccess.ps1
# 卸载并移除本地自签名证书：
powershell -ExecutionPolicy Bypass -File .\uninstall_uiaccess.ps1
```

该脚本会在本地生成自签名证书，并将程序安装到 `C:\Program Files\FluidCursor`。

## 从源码构建

需要 Visual Studio 2022（「使用 C++ 的桌面开发」工作负载）与 Windows 10/11 SDK：

```powershell
powershell -ExecutionPolicy Bypass -File .\build.ps1
```

构建产物在 `build\FluidCursor.exe`，脚本会自动把 `cursors\*.cur` 复制到 `build\cursors\`。离线渲染验证：

```powershell
.\build\FluidCursor.exe --render-custom custom-showcase.png
```

## 已知限制

- 仅支持 Windows 10/11 x64。
- exe 未做商业代码签名，首次运行可能触发 SmartScreen。
- 想保持 Vision 光标外观，必须保留 `cursors/` 文件夹；缺失时会回退到系统光标方案或内置 SDF 样式。

## 致谢与许可

基于 [lyfiiu/FluidCursor](https://github.com/lyfiiu/FluidCursor) 修改，保留其 MIT License。

[MIT](LICENSE)
