# 开发说明

拾光日记采用核心业务库、Linux 平台层与 GTK4 前端三层分离的 C17 架构，通过 Meson 静态库边界隔离纯数据逻辑、系统集成与界面渲染。

## 目录与模块分层

| 路径 | 构建目标与职责 |
| :--- | :--- |
| `include/shiguang/core/` | 与平台及图形工具包解耦的核心层公开头文件 |
| `include/shiguang/platform/` | 密钥环、HTTP 客户端、GTK 文件选择器及 Wayland 模糊控制接口定义 |
| `core/` | 静态库 `libshiguang_core.a`，涵盖文件读写、Frontmatter、Markdown 与 LaTeX AST 解析、ICU 分词统计、地点存储及迁移、AES-256-GCM 配置加解密与 `SgBackend` 统一门面 |
| `platform/linux/` | 静态库 `libshiguang_platform_linux.a`，集成 `libsecret-1` 与 KWallet D-Bus、`libsoup-3.0`、`GtkFileDialog` 及 `ext-background-effect-v1` 协议控制器 |
| `ui/gtk4/` | 可执行程序 `shiguang-diary`，包含 MD3 运行时样式表生成、Cairo 矢量图标、图像缓存、PangoCairo 公式绘制与各业务视图 |
| `data/` | `.desktop` 桌面入口、SVG 应用图标、GResource 清单及 `ext-background-effect-v1.xml` 协议定义 |
| `tools/` | 构建期位图图标生成器 `tools/generate_icon.c` |
| `tests/` | 针对核心业务逻辑的 C 单元测试集合 |

## 状态同步与异步边界

`core/app_backend.c` 中的 `SgBackend` 向上层视图提供线程安全的统一接口，内部通过 `state_mutex`、`trash_mutex` 与 `location_mutex` 分别保护目录状态、回收站变更及地点数据库读写，并在切换日记根目录时递增 `diary_generation` 代数同时清空 `SgSearchTextCache` 内存检索缓存。分词与文本统计模块 `SgAnalysisService` 在专用工作线程队列中串行调度 `SQLite` 索引写入与 ICU 词边界分词，并通过 `g_idle_add` 将重建进度投递回 GTK 主线程更新界面进度条。

界面层的耗时 I/O 操作（包括多文件并发加载、`libwebp` 与 `libavif` 图片后台解码、高德接口检索及统计重建）均交由 GLib `GTask` 后台线程执行，高德输入提示还借助 `SgCancelToken` 在用户继续输入时中断过时的 HTTP 请求。异步任务返回 GTK 主循环时核对窗口存活状态与 `diary_generation` 代数，保证切换日记目录或快速切换视图时丢弃过期回调结果。

## 主题系统与 Wayland 背景模糊

界面外观由 `ui/gtk4/theme_md3.c` 中的 `sg_md3_apply_theme` 动态构建浅色或深色 Material Design 3 样式表，以多层色调表面容器划分界面层级，并在外层容器 `.sg-window-frame` 上应用透明度设置。

当背景透明度大于 `0` 且运行在 Wayland 会话中时，窗口控制器按 GTK 运行时版本分发背景模糊通路。在 GTK `4.22` 及更高版本中，GTK 原生绑定 `ext-background-effect-v1` 并接管顶层 `wl_surface` 对应的效果对象，因此 `sg_gtk_wayland_blur_uses_css_backdrop` 在探测 `backdrop-filter` 解析支持后直接通过 CSS `backdrop-filter: blur(24px);` 驱动合成器模糊，同时跳过客户端协议绑定以避免 `background_effect_exists` 协议冲突；在低于 GTK `4.22` 的环境中，`sg_gtk_wayland_blur_attach` 通过 `gtk4-wayland` 获取原生 `wl_surface` 并绑定 `ext_background_effect_manager_v1`，随窗口尺寸变化提交或清空 `wl_region` 模糊区域。

| 环境变量 | 生效条件 | 作用说明 |
| :--- | :--- | :--- |
| `SHIGUANG_DISABLE_WAYLAND_BLUR` | 设为 `1` | 停用 `backdrop-filter` CSS 规则注入与客户端协议模糊控制 |
| `SHIGUANG_WAYLAND_BLUR_DEBUG` | 设为 `1` | 向标准错误输出模糊通路选择与区域提交诊断日志 |

## 构建测试与打包

使用标准 C17 编译器及 `warning_level=2` 编译选项构建，运行单元测试时使用隔离配置目录避免改动宿主环境：

```bash
meson setup build --prefix=/usr
meson compile -C build
SHIGUANG_CONFIG_DIR="$PWD/build/test-config" XDG_CONFIG_HOME="$PWD/build/test-xdg" meson test -C build --print-errorlogs
```

自动化测试覆盖文件、解析、统计与地点迁移四个核心目标：

| 测试名称 | 源码文件 | 验证范围 |
| :--- | :--- | :--- |
| `diary_files_media_trash` | `tests/test_diary_files.c` | 日期扫描排序、图片路径越级及协议拦截、媒体导入清洗、Frontmatter 扩展字段保留、回收站移入与冲突恢复 |
| `markdown_latex_models` | `tests/test_markdown_and_models.c` | Markdown 块级及行内 AST 解析、图片语法提取与清理、列表回车续写、LaTeX 公式 AST、按月分组与整月回忆计算 |
| `analysis_store_service` | `tests/test_analysis_store.c` | SQLite 索引重建、ICU 中文分词统计、连续天数与地点行政区聚合 |
| `location_store_service_migration_config` | `tests/test_location_and_migration.c` | 配置归一化、`AES-256-GCM` 密钥环加解密持久化、高德 POI 响应解析及历史地点迁移应用/跳过/撤回 |

在 Arch Linux 中可直接于仓库根目录执行 `makepkg` 根据 `PKGBUILD` 完成构建、单元测试检查与软件打包，打包过程中会在 `/usr/share/licenses/shiguang-diary/` 安装 `ext-background-effect-v1` 协议许可文件。
