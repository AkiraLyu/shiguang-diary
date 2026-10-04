# 拾光日记

面向 Windows 与 Linux 的本地 Markdown 日记查看与编辑器。日记以纯 Markdown 文件保存在用户选择的目录中，不依赖云端服务。界面使用 Noto Sans，以紧凑时间轴串联聊天气泡式日记卡片。

## 特性

- 时间轴、图库、日历、漫步、洞察与回收六种视图
- 实时自动保存与 Markdown 阅读预览
- 全文搜索与年月快速跳转
- 数学公式与本地图片
- 本地 SQLite 文本洞察与地点统计
- 高德地点搜索与静态地图
- 深色模式、界面缩放与窗口背景透明度
- Windows Acrylic 与 Linux Wayland 背景模糊

## 快速开始

开发运行需要 Node.js 24 或更高版本。Linux Wayland 环境还需要 C 编译器和 `wayland-scanner`，`npm start` 会自动构建背景模糊桥接库。

```bash
npm install --include=dev
npm start
```

启动后点击“选择或创建目录”打开日记库，也可以直接在系统目录选择器中新建文件夹。完整的环境要求、测试与打包流程见[开发与打包](docs/development.md)。

## 文档

| 文档 | 内容 |
| --- | --- |
| [使用指南](docs/usage.md) | 时间轴、图库、日历、漫步、洞察、编辑与回收站 |
| [Markdown 扩展](docs/markdown.md) | 数学公式、图片语法与导入 |
| [地点与地图](docs/location.md) | 高德 Key 配置、地点候选、地点统计与旧库迁移 |
| [外观与窗口](docs/appearance.md) | 设置项、背景透明度、Acrylic 与 Wayland 模糊 |
| [存储约定](docs/storage.md) | 目录结构、日记模板与本地数据库 |
| [开发与打包](docs/development.md) | 环境要求、渲染性能、测试、Windows 与 Arch Linux 打包 |
