# FreeIDE 生态实施计划

审查日期：2026-12-10。基线：`Free-IDE/FreeIDE` main `13ae29a1e1949ebd4c62020fb283fc4b8a550a9f`。

## 现状与结论

FreeIDE 是 HuxerUI 0.5.5 / C++20 / Lib-CodeEditor 应用，主项目已经位于仓库根目录。插件使用 Lib-PluginKit 原生 `.fpk`，不是 JavaScript 插件。主程序架构不因分发建设再次重构。

`v0.1.0` 正式发行已成功：10 个安装包、Windows/Android 两种 SDK ZIP、SHA256SUMS，共 13 项资产。Release Actions 由 `v*` tag 触发，用 GitHub CLI 发布，所有平台成功后才创建正式发行。旧 `plugin-side-panel-v0.1.0` 是历史插件发行，不是最新主程序。

初始审查时只有 `FreeIDE` 和 `plugin-side-panel` 两个公开组织仓库；用户确认后已按下表创建/复用五个仓库。现有官网在 `https://free-ide.github.io/FreeIDE/`。组织根网站、统一 install.sh 和已签名的在线软件源尚未部署。主仓库没有 Actions Secrets；没有生产仓库 GPG 公钥或已配置的签名密钥。SHA256SUMS 没有数字签名，不能作为发布者身份认证。

## 仓库职责与拟议布局

以下名称与公开仓库权限已由用户确认并创建；复用现有示例仓库并重命名，未覆盖已有发行。

| 仓库 | 职责 | 初始权限 |
| --- | --- | --- |
| `Free-IDE/FreeIDE`（已有） | 应用、API/SDK、构建测试、正式 Release | 受保护 main；tag 发布受控 |
| `Free-IDE/Plugin-Example`（复用重命名） | 独立 Plugin-Example、模板、实际 API 和 AI 开发指南、插件 tag 发布 | 插件维护者写；无需主仓库写权限 |
| `Free-IDE/FreeIDE-Plugins`（已创建） | 独立插件目录、元数据 schema、验证和静态市场 | 公共 PR；目录发布不执行插件源码 |
| `Free-IDE/FreeIDE-Repository`（已创建） | 校验稳定 Release、按发行版生成软件源、签名和发布 | 签名任务使用受保护 environment |
| `Free-IDE/FreeIDE-Website`（已创建） | 官网、下载、教程、项目路径安装脚本和市场入口 | 公共静态站；不持有私钥 |

Plugin-Example 保留原 plugin-side-panel 的历史、发行和 GitHub 重定向。FreeIDE-Website 使用项目 Pages，不额外创建组织根 Pages 仓库。

```text
FreeIDE/
  src/ platform/ resources/ plugin-sdk/ tests/
  .github/workflows/{ci,desktop,mobile,release}.yml
Plugin-Example/
  CMakeLists.txt plugin.json.in side_panel.cpp LICENSE
  docs/{compatibility,lifecycle,packaging,ai-agent-guide}.md
  .github/workflows/{ci,release}.yml
FreeIDE-Plugins/
  schema/plugin-index.schema.json
  plugins/<id>/catalog.json
  scripts/{validate,build_index}.py
  docs/ index/plugin-index.json
FreeIDE-Repository/
  policy/{supported-platforms,signing-key}.json
  keys/freeide.asc
  scripts/{fetch_release,build_repositories,verify_repositories}.py
  tests/ .github/workflows/{validate,publish}.yml
FreeIDE-Website/
  index.html install.sh docs/ plugins/
  .github/workflows/pages.yml
```

软件源拟以 `https://free-ide.github.io/FreeIDE-Repository/` 为静态基础地址；网站项目路径的 `install.sh` 明确引用它。网站与软件源各自部署，不让网站更新覆盖软件源目录。既有 `/FreeIDE/` 下载页在过渡期保留。

## Linux 支持边界

现有正式 Linux 包只构建 x86_64，构建机为 Ubuntu 24.04，硬依赖 GTK >= 4.14。当前生成器也只支持 Debian `amd64` 和 RPM `x86_64`。包管理器格式不代表跨发行版 ABI 兼容。

| 平台 | 当前可证实状态 | 上线门槛 |
| --- | --- | --- |
| Ubuntu 24.04 amd64 | 正式 DEB 构建与发布通过；目标基线 | 干净系统安装、启动、升级、卸载和签名源测试 |
| Debian 13 amd64 | 候选，尚未验收 | Debian runner/container 独立构建或验证 solver/ABI；不能直接沿用 Ubuntu 库包名 |
| Debian 12 / Ubuntu 22.04 | 默认 GTK 低于要求 | 暂拒绝；另研究独立运行时或调整依赖，不绕过检查 |
| Fedora / openSUSE | RPM 已生成，实际安装兼容未验收 | 各自原生构建、依赖解析及 GUI smoke；分源发布 |
| RHEL / Rocky / AlmaLinux | 未支持 | 确认可用系统 GTK/ABI 后决定；不能引入未经验证第三方源补依赖 |
| Linux ARM64 | 没有正式 Release 资产 | 原生 runner、依赖与 SDK 可用后加矩阵和仓库索引 |
| Arch / Tumbleweed | 未支持原生包安装 | 实需确认后增 PKGBUILD/原生测试；便携包仍受系统 ABI 限制 |
| Alpine/musl | 当前 glibc 构建不兼容 | 独立技术路线，当前安装脚本拒绝 |

已对正式 v0.1.0 x86_64 包测得 ELF 需求 GLIBC_2.38、GLIBCXX_3.4.31、CXXABI_1.3.15；DEB 依赖包括 libstdc++6 >=14、libglib2.0-0t64 >=2.79.0 和 GTK >=4.14。后续每个构建仍需重新测量并验证依赖解析。AppImage/tar 不能保证消除旧系统 GTK/glibc 限制。现有 RPM 不能仅以 `gtk4 >= 4.14` 宣称兼容所有 RPM 系发行版。

## 阶段与验收门

1. **审查（本阶段）**：真实仓库/API/发行/密钥配置审查；记录事实和缺口；运行现有测试；加固本地可验证问题。产出本计划、签名方案和测试报告。
2. **正式发行**：复用当前 tag 工作流，不重新上传或覆盖 v0.1.0。增加不可变发行保护、签名校验文件或受信任 provenance。生产签名前确认安全方案。
3. **软件源**：在确认的独立仓库先做测试环境；以临时测试密钥验 APT/RPM 生成与失败路径。生产信任锚经确认后才配置 environment/Secrets 并部署。
4. **安装脚本**：只为通过安装矩阵的系统生成可用入口。测试脚本的发行版/架构/root/网络/错误密钥/已存在配置；不能静默覆盖管理员配置。生产未就绪时明确退出，不给不可用的一行安装命令。
5. **独立插件目录**：与主程序发布分离；先验证 schema、包和静态目录，再决定主程序接入。用户此前选择手工下载，最新需求提出市场安装器；在目录可用、兼容策略和依赖机制明确前保留当前本地安装入口。
6. **插件开发文档与 CI**：复用侧栏示例，基于已发布 SDK 添加生命周期、UI/项目上下文/绘制边界、构建打包调试、AI 指南。tag CI 消费发布 SDK，不依赖主仓库 checkout。
7. **官网整合**：FreeIDE-Website 的项目 Pages 汇总下载、源配置、插件目录、更新与 FAQ。软件源/市场生成在 Actions，不在浏览器执行。

每阶段报告成功、失败和未测试项；只有对应测试通过才标为完成。

## 插件目录与实际运行时

当前只在 Windows x64 MSVC 和 Android 集成 FreeIDE 原生插件；底层 PluginKit 支持其他目标不等于 FreeIDE 已启用它们。支持三类 extension point：`freeide.side-panels`、`freeide.file-handlers`、`freeide.icon-themes`。`ProjectContext` 是环境数据，不是第四种扩展点。

运行时清单有 `schema_version/id/version/target/execution_modes/cpp_abi/extensions`，没有 min/max FreeIDE 版本和依赖解析字段。`sdk.json.freeide_version` 是 SDK 来源标签，不能说宿主按版本范围强制校验。当前有效兼容性主要是 exact target、C++ ABI、共享运行时；Android 还应记录 NDK/ABI/STL/构建配置。

拟议目录元数据（不是运行时 plugin.json）：

```json
{
  "schema_version": 1,
  "id": "freeide.example.side-panel",
  "name": "Side Panel Example",
  "description": "Independent left and right counter panels",
  "author": "FreeIDE contributors",
  "category": "examples",
  "license": "MIT",
  "repository": "https://github.com/Free-IDE/Plugin-Example",
  "releases": []
}
```

每个 release/artifact 从真实 `.fpk` 清单和 SDK 元数据提取 version、target、cpp_abi、configuration、build SDK version、download URL、sha256 与可选图标。min/max FreeIDE 和 dependencies 如加入目录，须标为目录声明并实现安装前校验；在宿主实际实现前不能宣称依赖自动安装/版本强制隔离。依赖解析还需定义版本语义、循环检测、冲突、失败回滚和卸载依赖行为。

插件仓库 PR 验证只下载校验包，拒绝可疑路径、损坏归档、重复版本和内容更改，不运行插件。市场中的作者字段不是信任证明。原生插件在进程内有宿主权限，仍需明确授权。

## 自动化与维护

- Release：受控 tag → 多平台构建 → 测试/包验证 → SHA256/签名或 provenance → draft 上传 → 全量检查 → 发布；已有正式版本拒绝覆盖。
- Repository：选定稳定发行 → 验证来源和完整性 → 包内身份/架构/内容/兼容检查 → 临时目录生成 → 签名 → 独立验证 → 发布单一 Pages artifact；失败保留上次站点。
- Plugin：开发者自身 tag 工作流 → 精确 SDK 构建 → `.fpk` + SHA256/来源证明 → 自身 Releases；目录通过 PR 独立收录。
- Website：已验证的元数据生成静态内容；安装脚本应静态可审阅、版本管理并与策略/公钥一致。
- 持续维护：签名过期监控和刷新、密钥轮换/撤销、历史包保留策略、Pages 体积/请求量预警；超过限额迁移对象存储/CDN。签名源 Valid-Until 需要周期性刷新工作流，须在上线时明确配置。

## 待确认的具体方案

1. 已按确认创建 FreeIDE-Plugins、FreeIDE-Repository、FreeIDE-Website，plugin-side-panel 重命名为 Plugin-Example。GitHub 重定向保留旧地址；后续文档使用新规范地址。
2. 生产 GPG 密钥由项目所有者离线生成并保管主密钥，只把专用签名子密钥和口令放入 `FreeIDE-Repository` 受保护 environment Secrets。先提交公钥、完整指纹和轮换策略，经审阅后部署。详见 signing-plan.md。
3. 官网默认地址为 `https://free-ide.github.io/FreeIDE-Website/`，组织根 `/install.sh` 尚无部署，需另建组织根站或自定义域名才能提供。
4. 第一版自动安装只开放完成实际安装测试的 x86_64 系统；不自动宣称所有 Debian/RPM 发行版和 ARM64 支持。
