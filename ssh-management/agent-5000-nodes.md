# 5000 台 Linux 主机的有代理方案：Puppet + Salt

本方案用 Puppet 管理长期期望状态，用 Salt 执行按需查询和操作；两者的 agent 都安装在受管主机上。它适合既要持续纠正配置漂移，又要集中执行临时任务的环境。两套系统有额外资源与运维成本，应先验证是否真的需要实时执行；如果 Puppet 的周期收敛已满足需求，可以先只部署 Puppet。

## 职责与结构

```text
                 Git / 代码审核 / 资产清单
                        │
         ┌──────────────┴──────────────┐
         │                             │
 Puppet CA / 控制平面            Salt 作业入口 / 权限控制
         │                             │
  负载均衡器 -> Puppet compilers     Salt master 或分区 master
         │          │                  │
         │       PuppetDB              │ 任务发布 / 结果回传
         │          │                  │
         └──── Puppet agent      Salt minion ────┘
                     5000 台受管主机
```

Puppet agent 周期性向 Puppet Server 请求编译后的 catalog，在本机应用资源并提交报告；PuppetDB 可集中查询事实、catalog 和报告。Salt master 发布作业，目标 minion 执行函数并回传结果；两者不是同一套 agent、协议或任务队列。Puppet 是期望状态的权威来源；Salt 主要负责查询、诊断和经过授权的一次性操作，不长期管理同一批 Puppet 资源。

例如：Puppet 管理 `/etc/ssh/sshd_config` 和 sshd 服务；Salt 可查询服务状态或执行批准的诊断。如果 Salt 临时修改该配置，下次 Puppet 运行可能将其改回。永久变更应先提交 Puppet 代码并经审批发布。紧急操作应记录临时偏差、有效期与后续合并或回滚计划。

## Puppet：配置下发、执行和报告

1. 代码经过 Git 审核和测试，部署到所有 compiler；所有 compiler 的代码与分类数据必须一致。
2. agent 以证书认证连接服务端，提交 facts 并请求 catalog。负载均衡将请求分配给可用 compiler；compiler 根据代码和节点信息生成 catalog。
3. agent 在本机比较实际状态与 catalog，并应用必要的变更。执行完成后发送报告；Puppet Server 可将报告转交 PuppetDB，供查询与告警。
4. 下一个周期再次检查，纠正受管理资源的漂移。catalog 的资源及其提供者需要分别验证幂等行为；任意 `exec` 不会天然幂等。

Agent 默认运行间隔通常是 30 分钟。5000 台按 30 分钟均匀分布，平均约 2.8 次 catalog 请求/秒；这是平均值，不代表峰值或所需 compiler 数。启用 `splay` 并错开上线、重启与发布，避免同时请求；`splay` 主要随机化启动后的首次运行，随后按间隔运行。测量编译耗时、缓存命中、报告大小、CPU 和数据库队列，再选择实例规格和 compiler 数。多 compiler 需要一致的代码、证书信任与负载均衡；CA、PuppetDB 和数据库也要有备份及故障恢复方案。[Puppet 扩容](https://help.puppet.com/core/current/Content/PuppetCore/server/scaling_puppet_server.htm)、[agent 配置](https://help.puppet.com/core/current/content/puppetcore/Markdown/configuration.htm)

对商业 Puppet Enterprise，版本文档给出特定条件下的 compiler 规划指导，但不应将其当作开源 Puppet Server 的通用容量保证。节点数、代码复杂度和运行周期均会改变实际容量；预留单个 compiler 失效后的余量并进行故障压测。

## Salt：按需分发和回传

Salt minion 与 master 建立并维持通信，master 根据目标选择器发布带 JID 的任务；minion 执行后将结果发回 master。默认架构的发布和返回通常使用 TCP 4505、4506，具体以版本、传输和配置为准。5000 个 agent 仍然意味着大量长期连接和资源消耗，只是连接模型与每次通过 SSH 登录不同；需监控 master 的 socket、CPU、内存、网络、认证、消息堆积和磁盘 I/O。[Salt 架构](https://docs.saltproject.io/en/master/topics/salt_system_architecture.html)

先在已授权的小型实验分组执行只读任务：

```bash
# 在 Salt master 上：仅选择测试命名空间，确认目标规则后运行
salt 'lab-test-*' test.ping
salt 'lab-test-*' cmd.run 'hostname'
```

`test.ping` 是 Salt 应用层响应，不是 ICMP。实际生产应从可信清单核对目标，限制命令权限和并发，并先在金丝雀节点执行。Salt 的 JID 用于查询作业；例如在 master 上运行 `salt-run jobs.lookup_jid <JID>` 查看已缓存的返回。默认 job cache 是临时存储，保留时间受配置控制，不是长期审计数据库。5000 台同时返回时要压测写入和文件数，考虑经过验证的外部 job cache / returner 及长期归档；不要简单关闭 job cache 来解决性能问题。[Salt 作业管理](https://docs.saltproject.io/en/master/topics/jobs/index.html)、[job cache](https://docs.saltproject.io/en/latest/topics/jobs/job_cache.html)

按区域分片、限制批次和并发，避免向 5000 台同时下发高负载作业。可根据网络和组织边界评估多 master、分区或 syndic；具体拓扑需要明确密钥管理、目标归属、结果汇总和故障切换，不能把多个 master 假设为自动共享队列或作业状态。minion 重连应错峰，防止 master 恢复时出现连接风暴。

## 离线、断线与中间结果

| 场景 | Puppet | Salt |
| --- | --- | --- |
| 目标离线 | 错过本次周期；恢复后在后续运行中请求和应用配置 | 可能错过发布或没有返回；必须对照目标快照识别缺失主机 |
| 执行后回传失败 | 本机可能已变更，中央报告可能缺失 | 任务可能已执行或仍在运行，master 未必拿到结果 |
| 控制端故障 | 编译、证书或报告链路受影响；恢复后检查最后成功时间 | 发布、返回和缓存可能受影响；查询 JID 与目标实际状态 |

两种方案都不保证故障时恰好一次执行，也不保证离线期间的命令自动补送或输出完整保存。Puppet 缓存 catalog 的使用取决于配置和故障条件，不能当作可靠作业队列。Salt 默认 job cache 和 minion 的运行中作业信息也不是持久消息队列。

为每次任务记录操作 ID、代码版本、目标快照、逐机状态和最后更新时间；把未返回的主机标记为未知，连接恢复后先核对实际状态再决定重试。对非幂等关键任务使用业务级去重和持久状态；长任务由本机服务或作业系统持久化进度和结果，再由 Salt 查询。分别设计 Puppet 报告、Salt 作业记录和外部日志的权限、保留、备份与恢复。

## 5000 台的部署与验收

1. 确定 OS、区域、目标运行周期、任务峰值、结果大小与恢复目标；根据风险明确 Puppet 和 Salt 各自允许修改的资源。
2. 先部署可恢复的 CA、负载均衡、compiler、PuppetDB 和 Salt 控制组件；建立版本固定、代码分发、证书和 minion 密钥注册及吊销流程。证书签发和 key 接受应验证主机身份，避免盲目自动信任。
3. 以 50、500、5000 台逐步上线，设置 agent 错峰、任务批次与资源上限。测量 Puppet 编译峰值和报告队列、Salt 并发连接、作业回传峰值及存储增长；按 N-1 故障场景压测，而不是凭节点数量猜硬件规格。
4. 演练单 compiler/master、数据库、网络和目标节点故障，检查缺报、重复执行、控制面恢复和代码一致性；验证备份恢复、密钥轮换和审计。
5. 长期监控最后一次成功运行、配置漂移、agent 在线率、任务未知状态和积压，并定期清理退役主机及凭据。

如果已经使用 Puppet Enterprise，也可评估其编排能力是否覆盖按需任务需求，避免维护第二套 agent；能力和规模应以所选版本和许可证为准。选择 Salt 的代价是多一套认证、网络、升级、审计与故障面；它提供与 Puppet 不同的远程执行机制，但不会自动解决所有断线和结果持久化问题。
