# FreeIDE 分发生态审查与测试报告

日期：2026-12-10。主线基线：`13ae29a`，本地工作分支：`ecosystem/distribution-audit`。

## 已核对的远程事实

- GitHub `Free-IDE/FreeIDE` main 指向 `13ae29a1e1949ebd4c62020fb283fc4b8a550a9f`。
- 正式 `v0.1.0` Release 已发布，非 draft、非 prerelease；包含 10 个应用安装包、2 个插件 SDK、SHA256SUMS。
- Release workflow `48324535596` 已成功；发布资产由 Actions 构建，再由 `gh release` 自动上传。
- 初始审查时为 FreeIDE、plugin-side-panel；用户确认后已创建 FreeIDE-Plugins、FreeIDE-Repository、FreeIDE-Website，并将原示例仓库复用重命名为 Plugin-Example。
- 主仓库 Actions Secrets 列表为空；github-pages environment 只有分支策略，没有 required reviewer 保护。
- `https://free-ide.github.io/FreeIDE/` 返回 200，已显示 v0.1.0。
- 组织根 `https://free-ide.github.io/` 未部署；新官网和插件市场分别使用项目路径 `/FreeIDE-Website/` 与 `/FreeIDE-Plugins/`，已返回 200。根 install.sh 不可用。
- `/FreeIDE/apt/dists/stable/InRelease` 与 `/FreeIDE/rpm/x86_64/repodata/repomd.xml.asc` 返回 404。现阶段不能声称在线签名软件源已可安装。

## 本地验证记录

| 项目 | 结果 | 范围 |
| --- | --- | --- |
| 原有 Python 发布/SDK/Pages 测试 | 11/11 通过 | 包版本、身份校验、分页、静态站、SDK 选择和归档 |
| Actionlint | 通过 | 现有工作流语法 |
| 根项目 Linux C++ 回归 | 前一轮 4/4 通过 | 主项目迁移已验收，本轮不重复核心重构 |
| 五平台构建/发行 | 已核对成功 Actions | Windows、Linux、macOS、Android、iOS；不等价于目标发行版安装验证 |
| 公网 Linux DEB/RPM 完整校验 | 通过 | 完整大小、Release SHA256SUMS 与资产摘要匹配；加固校验器检查真实 payload |
| 生产签名验证 | 未执行/未配置 | 不存在可核对的生产信任锚和 Secrets |
| Ubuntu/Debian/Fedora/RHEL/openSUSE 安装升级卸载 | 未执行 | 当前环境为 Android 上 Ubuntu ARM64，未具备这些干净系统/VM |
| 统一安装脚本异常路径 | 未执行 | 脚本尚未实现和部署 |
| 市场依赖解析/远程安装器 | 未实现 | 当前 FreeIDE 只提供组织链接和本地 `.fpk` 安装 |

## 本阶段新增验证结果

- **15/15 Python 测试通过**。新增真实微型 DEB tar payload 读取测试、路径穿越拒绝、链接逃逸/循环拒绝、伪造/空二进制拒绝、RPM XML 元数据字段校验、损坏 DEB 拒绝。
- 渲染后的 deb822 安装片段通过 `bash -n`，只检查语法，没有执行 sudo 或改写系统配置。
- 使用本地构建的惰性 DEB/RPM fixture 和一日有效的 **LOCAL TEST ONLY** RSA 密钥，完整运行软件源生成器成功。没有执行 fixture 中的程序，也没有导入生产密钥。
- `gpgv` 分别验证 APT InRelease、Release.gpg 和 RPM repomd.xml.asc；隔离 RPM 数据库验证 RPM 包 RSA/SHA256 签名、header/payload digests 均通过。
- 上述仅证明生成器和签名路径在本地 fixture 上工作，不代表真实发行包可在目标系统安装；APT/DNF 客户端安装、升级、卸载及多发行版运行仍未验收。
- 正式 x86_64 DEB（6,022,188 字节，SHA-256 `1b9853e52fa4b3038ee4b2515eb43ae46a889e071ef33041e59c7f1a99cbd6f7`）和 RPM（5,994,209 字节，SHA-256 `2cbea515c77e18ebd044774f0b0503414967302e639a84d48b25c78d9c1e9288`）下载完成，匹配 Release SHA256SUMS，且通过新校验器。只读取包和 ELF，没有执行包中程序。
- 正式 x86_64 ELF 的版本需求上限为 GLIBC_2.38、GLIBCXX_3.4.31、CXXABI_1.3.15。DEB 还声明 `libgtk-4-1 >=4.14`、`libstdc++6 >=14`、`libglib2.0-0t64 >=2.79.0`，依赖 GTK/Pango/Fontconfig/libsoup/Vulkan 等共享库；不能据此声称旧发行版可运行。

测试密钥只用于临时测试环境，不用于生产。Actionlint 和 `git diff --check` 均通过。

## 审查发现与处置

1. **发行页旧插件问题已解决**：正式应用 v0.1.0 已实际存在，不应再次创建同版本或覆盖资产。
2. **硬件/发行版范围**：正式 Linux 构建只有 x86_64，GTK >=4.14。Debian 12、Ubuntu 22.04 默认 GTK 不满足，企业级 RPM 兼容未验证；ARM64 软件源未实现。网站说明需收窄。
3. **包内路径验证**：旧 DEB listing 用 `lstrip('.')`，可能抹掉非法 `../` 前缀；仅检查路径名，不能排除用符号链接伪造二进制。正在改用真实 tar 成员/RPM 文件元数据验证。
4. **信任引导**：原 APT 说明没有强制核对公钥指纹，失败下载可能截断已有 keyring。改为临时文件、完整指纹比较、deb822 Signed-By 和拒绝覆盖不同配置的说明。
5. **生产密钥**：原 workflow 只有存在可选公钥时才约束导入密钥；当前没有 committed public key。上线前必须固定公钥/主指纹并保护 environment。
6. **源完整性与维护**：原生成器支持签名，但没有真实包管理器验收；APT 缺 Valid-Until/by-hash；签名缺失会退化成无源下载页。生产应失败关闭并保留上次部署。
7. **包 PATH**：现有系统包只安装 `/usr/lib/freeide/bin/FreeIDE`，缺少 `/usr/bin` 入口。需要在下一包版本修复并做实际原生安装测试，不能篡改现有 v0.1.0。
8. **插件 API 文档**：无当前运行时 host_version/依赖解析字段，不能照拟议市场 schema 虚构宿主能力。SDK provenance 与 target/cpp_abi 实际校验必须区分。

## 已建立的独立仓库（2026-12-10）

- **FreeIDE-Plugins**：23 项 Python 测试、真实 FPK 检查和 JS 搜索测试通过；GitHub catalog CI 和 Pages 部署成功，公开索引含 1 个真实插件。版本/依赖声明未被当前宿主实施，索引显式标记该限制。
- **FreeIDE-Repository**：27 项本地测试、临时测试密钥签名和真实发行资产的生成器验证通过；独立 CI 已通过。生产 key/policy 未启用，install.sh 拒绝执行；真实包管理器安装矩阵仍待 CI 验收。
- **FreeIDE-Website**：15 项 Node 测试通过；官网已返回 200。首次匿名 API 403 已以固定端点只读 CI token 修复。项目路径安装脚本是安全的 unavailable stub。
- **Plugin-Example**：6 项本地测试、两端发布 SDK 编译（含文档绘制/项目/生命周期 recipe）通过；已有 v0.1.0 未改动，开发文档与 AI 指南已提交，GitHub 独立构建 CI 运行中。尚无本轮 GUI 激活/卸载/升级测试，不将编译当作运行验收。

## 当前真实可用的入口

- 主程序下载：https://github.com/Free-IDE/FreeIDE/releases/tag/v0.1.0
- 独立官网：https://free-ide.github.io/FreeIDE-Website/
- 插件市场：https://free-ide.github.io/FreeIDE-Plugins/
- 旧官网下载页：https://free-ide.github.io/FreeIDE/
- 侧栏插件：https://github.com/Free-IDE/Plugin-Example/releases/tag/v0.1.0
- Git 安装/构建入口保持 README 中的项目指令。

在软件源和安装矩阵验收前，不提供看似已经可用的 `curl ... | sudo bash` 或 `apt install freeide` 一行入口。
