# 开发与打包

## 环境要求

开发运行需要 Node.js 24 或更高版本，项目会安装 Electron 43。文本洞察使用 Electron 内置的 SQLite。

Linux Wayland 开发环境还需要 C 编译器和 `wayland-scanner`，`npm start` 会自动构建背景模糊桥接库。

## 启动

```bash
npm install --include=dev
npm start
```

## 浏览器开发模式

项目包含一个不依赖 Electron 的浏览器开发模式，用于调试界面：

```bash
npm run start:web
```

## 渲染性能

时间轴针对数千篇日记进行了优化：启动阶段只扫描日期索引，正文按可见区域分批加载；页面仅渲染当前月份附近的小窗口，并在跨月时增量复用已有节点。桌面端图片通过受限本地协议流式读取和异步解码，避免大体积 Base64 阻塞滚动。

## 测试

```bash
npm test
```

测试围绕日记读写、搜索、图片、回收恢复、地点迁移和统计结果验证功能。网页接口测试使用工作区内的临时日记库和真实 HTTP 请求；Wayland 模糊测试检查实际协议消息。

测试不应通过读取源码、匹配函数名或调用写法、固定 CSS 数值来约束实现，也不应依赖随机洗牌的某一种排列或缓存的内部字段。原生窗口效果、系统目录选择器和不同平台的安装包需要在对应平台做冒烟验证。

## Windows 打包

在 Windows 10/11 x64 上安装依赖后，可以同时生成 NSIS 安装程序和免安装便携版：

```powershell
npm install --include=dev
npm run build:win
```

在 Windows 上也可以直接运行 `npm run build`，平台分发脚本会自动选择 Windows 构建流程。

产物位于 `dist/`。若只需生成可直接运行的解包目录进行冒烟测试：

```powershell
npm run pack:win
```

Windows 包仅包含应用代码和静态资源，不包含仓库中的 `Diary`、`.shiguang` 或其他日记数据。正式分发前应为安装程序进行 Windows 代码签名。

## Arch Linux 打包

项目通过 `PKGBUILD` 生成原生 Arch Linux 包。包内安装应用代码、静态资源和仅用于 Wayland 的小型背景模糊桥接库，运行时直接调用系统的 `/usr/bin/electron`，不捆绑 Electron：

```bash
makepkg --force --cleanbuild
```

也可以使用等价的 npm 脚本，该脚本会自动选择 Arch Linux 构建流程并重新生成应用图标：

```bash
npm run build
```

显式脚本为 `npm run build:arch`。

产物为项目根目录下的 `shiguang-diary-1.0.0-1-x86_64.pkg.tar.zst`。安装并启动：

```bash
run0 pacman -U ./shiguang-diary-1.0.0-1-x86_64.pkg.tar.zst
shiguang-diary
```

运行依赖由 `PKGBUILD` 声明为 `electron>=43` 和 `xdg-desktop-portal`。卸载应用不会触碰用户选择的日记目录及其中的 SQLite 分析索引和地点数据。
