# 存储约定

桌面应用只读写用户明确选择的目录，文件严格采用以下结构：

```text
Diary/
├── .shiguang/
│   ├── analysis.sqlite3
│   ├── locations.sqlite3
│   └── backups/
│       └── locations-before-*.sqlite3
├── 0.media/
│   └── yyyy-mm-dd/
│       └── image.png
└── yyyy/
    └── yyyy-mm-dd.md
```

## 本地数据库

`.shiguang/analysis.sqlite3` 是可随时重建的本地派生索引，不保存日记原文。

`.shiguang/locations.sqlite3` 保存用户确认的地点名称、高德 POI、GCJ-02 经纬度和坐标系。这些信息不会新增或改写 Frontmatter 字段。地点数据库不是派生索引，备份日记库时应一并保留。SQLite 的 WAL 临时文件可能在应用运行期间出现在同一目录中。

地点数据库同时保存原始地点文字的绑定、批量迁移批次、跳过项和撤销信息。`.shiguang/backups/` 中的迁移前备份也应随日记库保留。版本 1 地点数据库会在首次打开时原地升级并回填原始地点绑定，已有坐标不会丢失。

## 日记模板

新日记使用以下模板：

```markdown
---
时间: 2024-12-17 23:13
天气:
地点:
---
```

`时间` 会在创建日记时自动写入当前本地时间。

## 回收站

删除的日记移入日记库根目录的 `.Trash`，查看与恢复方式见[使用指南](usage.md)。

## 图片

导入的图片复制到 `0.media/yyyy-mm-dd/`，语法与格式限制见 [Markdown 扩展](markdown.md)。
