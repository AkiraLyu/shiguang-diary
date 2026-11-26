# 拾光日记

拾光日记是面向 Linux 桌面的本地 Markdown 日记应用，由 C17 核心业务库、Linux 平台适配层与原生 GTK4 界面构成。全部日记正文按年份归档为本地 `.md` 文件，应用内置全文检索、中文分词统计、高德地点坐标绑定与回收站恢复功能，所有日记数据与派生索引均保存在用户选定的本地目录中。

## 核心能力

主窗口通过时间轴展示按年月倒序排列的日记卡片，支持卡片内直接编辑与自动保存，并提取正文里的本地图片生成缩略图预览与缩放灯箱。除时间轴与图片画廊外，侧栏提供年度写作热力日历、随机漫步与整月回忆卡片、基于 SQLite 与 ICU 分词的数据统计及词云面板，以及用于恢复或彻底清理已删条目的回收站。阅读与编辑区原生解析常用 Markdown 语法与 LaTeX 数学公式，确认过的高德地点坐标独立存入本地数据库，以便查看足迹地图或批量迁移历史纯文本地点。

## 系统依赖

在 Arch Linux 或兼容发行版上编译本软件，需要安装以下开发工具与运行时依赖包：

| 类别 | 依赖包 |
| :--- | :--- |
| 构建工具 | `meson`、`ninja`、`pkgconf`、`wayland-protocols` |
| 核心库 | `sqlite`、`icu`、`openssl`、`yyjson` |
| 桌面与图像库 | `gtk4`、`glib2`、`gdk-pixbuf2`、`cairo`、`pango`、`libwebp`、`libavif` |
| 系统集成库 | `libsecret`、`libsoup3`、`wayland` |

## 构建与安装

克隆仓库后执行下列步骤完成编译、单元测试验证与安装部署：

1. 在仓库根目录初始化构建目录并设置安装前缀：

   ```bash
   meson setup build --prefix=/usr
   ```

2. 编译应用可执行文件与图标资源：

   ```bash
   meson compile -C build
   ```

3. 使用隔离的配置环境变量运行核心单元测试：

   ```bash
   SHIGUANG_CONFIG_DIR="$PWD/build/test-config" XDG_CONFIG_HOME="$PWD/build/test-xdg" meson test -C build --print-errorlogs
   ```

4. 验证安装目录结构或使用仓库根目录下的 `PKGBUILD` 构建 Arch Linux 软件包：

   ```bash
   DESTDIR="$PWD/build/pkgroot" meson install -C build
   ```

## 文档索引

| 文档 | 适用对象与内容 |
| :--- | :--- |
| [使用指南](docs/usage.md) | 界面视图、撰写快捷键、Markdown 与公式语法、高德地点配置、外观设置及目录存储规范 |
| [开发说明](docs/development.md) | 模块分层、异步并发约定、主题与 Wayland 背景模糊机制以及测试构建流程 |
