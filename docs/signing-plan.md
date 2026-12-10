# FreeIDE 分发签名安全方案（待确认）

本文件是上线前方案，不代表生产签名已配置。现有 `v0.1.0` 发行不覆盖、不重签替换；仓库签名只操作独立复制件。

## 信任边界

SHA-256 检测字节变化，不能证明发布者身份。软件源 GPG 签名保证被授权仓库发布的包和索引；它也不能单独消除构建或 GitHub 账号被攻破的风险。插件作者名称和目录收录不代表原生代码可信。

## 密钥与权限

- 项目所有者在可信离线环境生成主密钥、撤销证书和备份；主私钥不进入 CI 或 Git。
- 生产优先使用具到期日的专用 RSA3072/RSA4096 签名子密钥（兼容目标发行版的 RPM/GnuPG），主密钥仅认证/轮换。具体算法需通过目标系统签名测试再定。
- 在 `FreeIDE-Repository` 创建受保护的 `repository-signing` environment：仅允许 main 或受控发布分支；需管理员审批；禁用不必要的旁路。
- Secrets：`REPOSITORY_GPG_PRIVATE_KEY`（仅签名子密钥）、`REPOSITORY_GPG_PASSPHRASE`。它们不得出现在日志、命令参数、报告或公开文件中。
- 公钥和完整主指纹提交在 keys/；独立发布页面和开发文档同时公布。CI 无已审阅公钥/预期指纹时必须失败，不能接受任意第一把密钥。
- GitHub token 最小权限：下载只读 contents；签名构建不需组织管理；Pages deploy 仅 pages:write/id-token:write；跨仓库自动提议优先使用最小权限 GitHub App。

## CI 签名流程

1. 只接收允许的正式 Release，验证来源、资产名、checksum 和可用 provenance；不在 PR 工作流导入生产私钥。
2. keyring 用 runner 临时目录和 0700 权限；导入后核对主指纹、签名子密钥、到期/撤销状态。
3. 在临时树复制包：DEB 用 APT Release/InRelease 认证索引和包 hash；RPM 对包签名并生成带 detached signature 的 repomd.xml。
4. APT 增加有限 Valid-Until，并安排元数据刷新；增加 Acquire-By-Hash 及不可变索引路径缓解更新期间 hash mismatch。
5. 用独立公钥 keyring 执行 gpgv、rpm --checksig；再在目标系统执行 APT/DNF 客户端测试。测试错密钥、损坏包和索引拒绝。
6. 全部成功才上传完整 Pages artifact；签名配置缺失、包不完整或验证失败则终止，保留上次可用部署。
7. finally 中清理临时 keyring、口令文件并结束 gpg-agent；生产私钥永不写入源码或构建产物。

## 安装引导

- 根安装脚本不直接下载执行二进制；最终调用系统包管理器。
- 下载公钥到私有临时文件；用 GnuPG 提取完整主指纹与脚本中经审查固定值比较，检查撤销/到期和签名能力；验证通过后才安装独立 keyring。
- APT 用 deb822 `.sources` 和 Signed-By；RPM 要求 gpgcheck=1、repo_gpgcheck=1，避免 --nogpgcheck。禁止 apt-key、trusted=yes 和禁用 TLS 验证。
- 不覆盖内容不同的现有 sources/keyring/repo 文件；识别已正确配置时保持幂等，否则明确报告并退出。
- 发行版/版本/架构按测试白名单匹配；不满足最低 GTK/glibc/libstdc++ 时拒绝原生安装，可给出真实适配路径。
- 提供先下载、审阅脚本再以 sudo 执行的方式；简写 `curl ... | sudo bash` 仅在实际入口和固定信任锚上线后公布。

## 轮换与事故

至少在到期前完成公钥更新和重叠签名窗口。保留旧索引、公钥和撤销信息；出现泄露时暂停签名发布、撤销子密钥、发布事故公告并通过独立渠道发布新指纹。需要定义历史包保留期和跨密钥验证路径。

## 本轮不执行

没有生成生产 GPG 密钥，没有写入 Secrets，没有改变 protected environments，没有创建新仓库，没有替换已发布资产。用户确认本方案和仓库名称/权限后才执行生产配置。
