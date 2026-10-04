# 外观与窗口

## 设置面板

设置面板可以调整以下项目：

- 界面缩放比例（80%–150%）
- 深色模式
- 背景透明度（0%–100%）
- 右侧年月快速导航的显示状态
- 密钥保护后端（Windows 使用系统凭据保护；Linux 可选择自动、KWallet 或 GNOME Libsecret）
- 高德 Web 服务 Key（用于地点搜索，配置方式见[地点与地图](location.md)）
- 本地 Diary 目录

设置持久化到 Electron 平台应用数据目录中的 `config.json`，下次启动自动恢复。Linux 遵循 `$XDG_CONFIG_HOME`，Windows 使用当前用户的应用数据目录。

## 背景透明度

背景透明度只改变窗口结构背景的 alpha，不会对整个窗口设置 opacity，因此文字、图标和交互控件保持完整不透明。

### Windows

Windows 使用透明的无边框窗口和原生 Window Controls Overlay，保留系统最小化、最大化与关闭按钮。

在 Windows 11 22H2 及更高版本上，透明度大于 0 时通过 Electron 官方 `backgroundMaterial: 'acrylic'` 接口启用 DWM Desktop Acrylic 背景模糊；透明度回到 0 时停用该材质。旧版 Windows 或系统关闭视觉效果时退化为仅透明，不加载第三方原生模块。

### Linux Wayland

Linux Wayland 在合成器公布模糊能力时，通过 [`ext-background-effect-v1`](https://wayland.app/protocols/ext-background-effect-v1) 为整个顶层窗口的透明区域请求背景模糊。模糊算法和强度由合成器决定；X11 或不支持该协议的 Wayland 合成器会退化为仅透明，不影响启动。

Electron 没有公开协议要求的 `wl_surface`，项目把兼容逻辑隔离在只随 Linux Wayland 启动的连接桥接库中，Windows 不会构建或加载该库。

| 环境变量 | 作用 |
| --- | --- |
| `SHIGUANG_DISABLE_WAYLAND_BLUR=1` | 禁用 Wayland 模糊桥接 |
| `SHIGUANG_WAYLAND_BLUR_DEBUG=1` | 输出协议协商调试信息 |

## 窗口状态

应用保存最近一次非最大化窗口的宽高和最大化状态。如果在最大化时关闭，下次仍以最大化打开；退出最大化后恢复此前的窗口大小。
