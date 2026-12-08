# FreeIDE 插件索引

[GitHub Pages 上的 `plugins.json`](https://free-ide.github.io/FreeIDE/plugins.json) 由 [.github/scripts/build_plugin_registry.py](../.github/scripts/build_plugin_registry.py) 从 [registry/plugins.json](plugins.json) 校验并生成。已发布的旧版客户端仍可访问 [兼容索引](https://12zhan.github.io/FreeIDE/plugins.json)。

## 提交插件发行记录

在 `plugins` 数组中为每个 `(id, version)` 添加一条发行记录。完整字段及约束见 [JSON Schema](plugins.schema.json)。

- `id` 和 `version` 必须与包中的 `plugin.json` 一致。`version` 是无前导零的 `major.minor.patch`，例如 `0.1.0`。
- `description` 和 `author` 用于显示。`repository` 指向插件的 HTTPS 源码仓库。
- `artifacts` 至少包含一个可下载的 `.fpk`。每项的 `target` 必须与包清单一致，`cpp_abi` 使用构建所用 FreeIDE SDK 中 `cpp-abi.txt` 的原值，`host_version` 是该 SDK 对应的 FreeIDE 版本。客户端按这三个值精确匹配。
- `url` 指向已公开发布的 HTTPS `.fpk`。下载地址和仓库地址不得含用户信息或 URL 片段。`sha256` 是实际发行包的 64 位小写十六进制 SHA-256，可运行 `sha256sum` 计算。
- 同一发行记录的 `(target, host_version, cpp_abi)` 必须唯一。索引最多容纳 512 条发行记录，每条最多 64 个包，生成的 UTF-8 文件最多 1 MiB。

目标名称来自 Lib-PluginKit。当前 FreeIDE 的原生插件宿主支持 Windows x86_64、Android arm64-v8a 和 Android x86_64。

提交时请提供对应的 Release 和 SHA-256 校验值，供审核者核对下载地址和包元数据。生成器只校验索引的结构和字段，SHA-256 供客户端下载后校验文件完整性。原生插件可能在 FreeIDE 进程中执行，校验值无法证明发布者身份。

## 本地校验

从仓库根目录运行以下命令。省略 `--output` 时只校验源文件。生成格式固定，发行记录按 `id` 和数字版本排序。

```sh
python3 -m pip install -r registry/requirements.txt
python3 .github/scripts/build_plugin_registry.py
python3 -m unittest discover -s registry/tests -v
python3 .github/scripts/build_plugin_registry.py --output /tmp/freeide-plugins.json
```

[Pages 工作流](../.github/workflows/pages.yml) 在插件索引相关 PR 上运行校验和独立测试，在正常部署时把生成的 `plugins.json` 放入网站根目录。
