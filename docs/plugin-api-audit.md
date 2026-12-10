# FreeIDE 原生插件 API 审查

本页记录 2026-12-10 审查到的真实接口，用于后续独立 Plugin-Example 文档与市场规范，不能当作尚未实现功能的承诺。宿主 Lib-PluginKit pin：`e33d3c2605a36565aea6474e2133b129ef48c77b`。

## 已有接口

| 接口 | 实际用途 | 头文件 |
| --- | --- | --- |
| `freeide::plugins::SidePanel` | `Content()` 返回 HuxerUI View；工作台左右侧栏 | `freeide_side_panel.h` |
| `freeide::plugins::FileHandler` | `OpenText(name, bytes)` 返回文本预览或 nullopt 拒绝 | `freeide_file_handler.h` |
| `freeide::plugins::IconTheme` | `Resolve(IconRequest)` 返回 ImageAsset 或 nullopt | `freeide_icon_theme.h` |
| `freeide::plugins::ProjectContext` | 从 HuxerUI environment 读取当前项目名称、引用、可选本地路径 | `freeide_project.h` |

ProjectContext 不是 extension point。当前只注册 `freeide.side-panels`、`freeide.file-handlers`、`freeide.icon-themes`。FreeIDE 使用进程内执行；原生插件拥有宿主进程的权限，不能声称有权限沙箱。

## 版本与兼容

正式 SDK ZIP 的 `sdk.json` 给出 freeide_version、target、configuration、cpp_abi、huxerui_version。Android 还含 NDK、platform、ABI、STL。原始 CMake SDK target 目录不自动生成 sdk.json；发布打包脚本才补充它。

宿主实际检查目标平台、C++ ABI 和共享 runtime 身份。运行时清单没有 `host_version`、min/max FreeIDE 或依赖自动安装接口。目录可以记录兼容声明，但需要自己的验证，不能描述成宿主已经强制实施。

现有已发布 SDK：

- Windows x86_64 MSVC、Release、HuxerUI 0.5.5；ABI `release-0.5.5:msvc=143:iterators=0:dynamic-crt`。
- Android arm64-v8a、RelWithDebInfo、NDK 29.0.14206865、android-23、c++_shared；ABI `android-15f57a4f4698df409318d69c-29.0-arm64-v8a-release:libc++=1`。

这些值是本次 SDK 的事实，开发者必须读取自己实际使用的 SDK，不能把本文值写死到未来插件。

## 清单与生命周期

清单字段为 `schema_version`、`id`、`version`、`target`、`execution_modes`、`cpp_abi`、`extensions`。`hpk_add_plugin` 生成 target 和 ABI。示例使用 `BindExtension<Interface, Implementation>` 创建工厂，再 `HPK_EXPORT_PLUGIN` 导出；按扩展点保持清单工厂顺序。

底层 SDK 提供可选 `OnActivate(const PluginContext&)` 和 `OnDeactivate(const PluginContext&)`。PluginContext 提供 Info、只读 bundle 目录、可写数据目录、设置快照和资源；实例可通过构造函数接收它。设置 schema 是底层 PluginKit 能力，当前 FreeIDE 尚无已验证的设置管理 UI。

SidePanel::Content 在 UI 线程调用。宿主保留扩展 handle，直到 view 和回调被拆除；停用/卸载等待面板释放。不要把实例、View 或捕获实例的任务留在已经销毁的挂载之外。

## 三类扩展的边界

- Side panel metadata：包内 id、非空单行 title（最多 128 UTF-8 字节）、side 为 left/right，可选 icon hint。当前识别 outline/search/folder/code，其余回退默认图标。
- File handler metadata：suffixes 为 1..64 个点前缀后缀，匹配大小写不敏感、优先最长后缀；可选图标 text/code/image/archive/data。返回值为只读文本预览，当前处理上限 8 MiB。保存副本不修改原特殊格式。
- Icon theme：当前宿主选择首个图标主题扩展。示例清单 metadata.name 未被宿主用作选择/显示依据，不应写成有效配置 API。
- UI、布局、自定义绘制使用当前 HuxerUI 公开接口。后续教程必须引用真实 SDK 示例并实编译；没有单独的 FreeIDE 绘制 API 可虚构。

## AI Agent 开发检查顺序

1. 读取下载 SDK 的 sdk.json、cpp-abi.txt、相关 FreeIDE 头文件、PluginKit plugin.h 和示例。
2. 确认宿主平台、配置、HuxerUI、Android NDK/STL/runtime，一次只构建一组兼容制品。
3. 只使用已注册扩展点，不增加未实现的依赖字段或 worker 模式。
4. 修改插件自身 id/version 与文档，保持清单/工厂对应顺序。
5. 使用 SDK 的 CMake helper 和 pack_fpk.py；核对最终包清单与 SHA256。
6. 在匹配宿主中实测安装、激活、功能、停用、卸载、重启更新和不兼容拒绝，未测试项写明。
7. 发布在开发者自己的 Releases，主程序无需修改。目录收录另走元数据 PR。

正式独立示例文档还需补齐：按 SDK 构建的 tag CI、调试与日志、资源/任务释放、自定义绘制实编译样例、不同 ABI 和损坏包测试。现有 `plugin-side-panel` 仓库应直接扩充，不另建重复示例仓库。
