# 5000 台 Linux 主机的无代理方案：Ansible SSH 直连、AWX 与 Rundeck

本文介绍 Ansible 通过 SSH 管理 Linux 主机的原理、命令和 Playbook，再比较直接使用 Ansible、AWX 和 Rundeck 管理约 5000 台机器的方案。目标主机数量不等于同时执行任务的数量；文中的并发和节点数量均是压测起点，需要根据网络、任务和服务目标调整。

## Ansible 有 agent 吗？

本文讨论 Ansible 管理 Linux 主机时常用的 SSH 连接方式。Ansible 通常是 **agentless（无常驻代理）** 的：受管主机不需要安装一个一直运行、等待控制端命令的 Ansible agent。控制端按需通过 SSH 连接目标，在远端执行临时模块并收集结果。远端仍需要 SSH 服务、可登录账户和适当权限；多数 POSIX 模块还需要 Python。

`ssh-agent` 是另一回事：它通常运行在发起 SSH 连接的一侧，帮助 SSH 客户端使用已加载的私钥进行认证。它不负责调度 Ansible 任务，也不是安装在受管主机上的 Ansible agent。SSH agent forwarding 也是单独的功能，本例不需要开启。

部分自动化平台可能有独立执行节点或其他连接方式；不要把这些组件与本文的普通 Ansible SSH 模式混为一谈。[Ansible SSH 连接插件文档](https://docs.ansible.com/projects/ansible/latest/collections/ansible/builtin/ssh_connection.html)

## 整体结构

```text
控制节点                                   受管节点
┌──────────────────────┐                 ┌──────────────────────┐
│ inventory：目标与变量 │                 │ sshd               │
│ playbook：任务定义   │  SSH 加密连接   │  └─ 临时模块进程    │
│ Ansible：调度与收集  │ ──────────────> │      └─ 目标命令     │
│ callback：显示结果   │ <────────────── │  模块结果           │
└──────────────────────┘                 └──────────────────────┘
```

控制节点决定对哪些主机运行什么任务，并通过连接插件通信。模块通常在受管节点运行；它可以执行命令、检查或修改系统状态，然后返回结构化结果。部分 action 插件和模块会在控制端完成部分或全部工作，因此不是所有任务都遵循完全相同的远端执行路径。[模块介绍](https://docs.ansible.com/projects/ansible/latest/module_plugin_guide/modules_intro.html)

## 动手例子：在两台主机查看主机名

假设控制节点已安装 Ansible，两台 Linux 主机已运行 SSH 服务，`lab` 用户有权登录，控制节点能够验证主机密钥并使用 SSH 密钥认证。把下面内容保存为 `inventory.ini`，将地址替换成自己的主机：

```ini
[labservers]
server1 ansible_host=192.0.2.11 ansible_user=lab
server2 ansible_host=192.0.2.12 ansible_user=lab
```

`server1` 和 `server2` 是清单中的名称，`ansible_host` 是实际连接地址，`ansible_user` 是远端登录账户。示例 IP 仅用于说明。先通过可信渠道核对并保存服务器的 SSH 主机密钥，再运行：

```bash
ansible-inventory -i inventory.ini --graph
ansible labservers -i inventory.ini -m ansible.builtin.ping
ansible labservers -i inventory.ini -m ansible.builtin.command -a 'hostname' -f 2
```

第一条检查分组；第二条测试 Ansible 登录和模块执行，并非 ICMP ping；第三条在两台主机上运行 `hostname`，`-f 2` 最多使用两个并发 worker。大多数 POSIX 模块依赖远端 Python；如目标尚未安装 Python，可考虑用于引导的 `ansible.builtin.raw`，它有不同的执行和返回行为。

第三条是一个临时执行任务的 **ad hoc 命令**，不需要编写 Playbook。各部分的含义如下：

| 部分 | 作用 |
| --- | --- |
| `ansible` | 运行 Ansible 的 ad hoc 命令。 |
| `labservers` | 选择 inventory 中的目标主机组。 |
| `-i inventory.ini` | 指定主机清单文件。 |
| `-m ansible.builtin.command` | 使用 Ansible 内置的 `command` 模块执行命令。 |
| `-a 'hostname'` | 向模块传入参数，这里是远端要运行的 `hostname`。 |
| `-f 2` | 最多使用两个并发 worker；其他目标等待空闲 worker。 |

例如有三台目标时，可以先并发处理两台，再处理第三台。每台主机执行完成后，结果通过 SSH 返回控制节点：

```text
server1 | CHANGED | rc=0 >>
server1
server2 | CHANGED | rc=0 >>
server2
```

`rc=0` 表示远端命令成功退出。`command` 模块默认可能显示 `CHANGED`，不一定表示 `hostname` 修改了系统。`command` 不通过 shell 解析 `|`、`>` 等符号；需要管道或重定向时，可使用 `ansible.builtin.shell`，并注意引用和输入安全。

## 一条命令如何分发和执行

以 `command` 模块运行 `hostname` 为例：

1. **选目标**：控制节点解析 inventory 中的 `labservers`，得到两台主机及各自的地址、用户等变量。
2. **调度**：Ansible 为每台主机安排任务，受 `forks` 等并发设置限制。它不是把任务交给服务器上的常驻 Ansible 调度器。
3. **连接和认证**：默认 SSH 连接插件调用控制节点的 SSH 客户端；SSH 校验服务器身份，随后使用密钥等方式认证用户。SSH 连接可按配置复用。
4. **准备执行**：控制端准备模块及参数。常见方式是在目标主机临时目录放置模块并执行，完成后通常清理；启用 pipelining 时，许多模块可通过 SSH 管道执行，减少传输操作。具体细节随模块、连接插件和配置变化。
5. **远端执行**：远端 SSH 服务以登录用户身份启动进程；`command` 模块调用 `hostname` 并收集退出码、标准输出和标准错误。如果配置 `become`，还会按配置通过 sudo 等方式提权。
6. **回传和展示**：模块将结果编码为 JSON，通过 SSH 返回控制端；控制端解析结果并交给 callback 插件显示，也可以在 playbook 中用 `register` 保存供后续任务使用。模块数据中的 `stdout` 是目标命令的输出；模块自身用于回传的 stdout 是包含这些字段的结构化结果。[模块执行流程](https://docs.ansible.com/projects/ansible/latest/dev_guide/developing_program_flow_modules.html)

对软件包、文件和服务等状态管理，优先考虑相应模块，以便表达期望状态并利用模块的幂等行为。模块结果字段和终端显示因模块、失败阶段及 callback 插件而异；敏感任务可使用 `no_log: true` 减少 Ansible 日志泄露。

## 完整例子：执行命令、处理错误并汇总

在阅读下面的 Playbook 前，先认识几种会一起出现的符号。**它们分别属于 YAML 和 Jinja 表达式，含义不同。**

在 `{{ ... }}` 中，`|` 是 **Jinja 过滤器管道**，不是逻辑“或”。例如：

```yaml
value: "{{ result.rc | default(-1) | int }}"
```

这里先读取 `result.rc`；如果它未定义，`default(-1)` 提供 `-1`；接着 `int` 将结果转为整数。`{{ ... }}` 表示让 Ansible 计算其中的 Jinja 表达式，并把结果用于这个值。

逻辑“或”写作 `or`。例如下面的表达式判断：主机不可达，**或者**结果字典为空：

```yaml
status: >-
  {{ 'unknown' if (result.unreachable | default(false) or result | length == 0)
     else 'known' }}
```

其中两个 `|` 分别将值传给 `default(false)` 和 `length` 过滤器；`or` 才负责连接两个条件。`status: >-` 中的 `>-` 则是 **YAML 的多行字符串写法**：允许把一段长表达式分行书写，并折叠成一个字符串。它不是过滤器，也不是判断条件。

后面的示例会把 `server1` 的实际结果代入这些表达式，逐步解释每个字段如何得到。

下面通过 SSH 在每台目标机运行只读的 `hostname`，把每台返回的 `stdout`、`stderr` 和 `rc` 汇总为控制节点上的 JSON 文件。为了演示失败处理，它会继续收集其他主机的结果；最终只要有失败或未知状态，playbook 就返回失败。

使用前面的 `inventory.ini`，把以下内容保存为 `collect-hostnames.yml`：

```yaml
---
- name: Collect and summarize hostnames
  hosts: labservers
  gather_facts: false
  strategy: linear
  tasks:
    - name: Run a read-only command on each target
      ansible.builtin.command: hostname
      register: hostname_result
      changed_when: false
      ignore_errors: true
      ignore_unreachable: true

    - name: Collect results for selected hosts
      ansible.builtin.set_fact:
        collected_results: "{{ (collected_results | default([])) + [host_result] }}"
      vars:
        result: "{{ hostvars[item].hostname_result | default({}) }}"
        host_result:
          host: "{{ item }}"
          status: >-
            {{ 'unknown' if (result.unreachable | default(false) or result | length == 0)
               else 'failed' if (result.failed | default(false))
               else 'ok' if (result.rc | default(-1) | int == 0)
               else 'failed' }}
          rc: "{{ result.rc | default(none) }}"
          stdout: "{{ result.stdout | default('') }}"
          stderr: "{{ result.stderr | default('') }}"
          message: "{{ result.msg | default('') }}"
      loop: "{{ ansible_play_hosts_all }}"
      loop_control:
        label: "{{ item }}"
      run_once: true
      delegate_to: localhost
      no_log: true

    - name: Save the summary on the controller
      ansible.builtin.copy:
        content: "{{ collected_results | to_nice_json }}\n"
        dest: "{{ playbook_dir }}/hostname-results.json"
        mode: '0600'
      run_once: true
      delegate_to: localhost

    - name: Show result counts
      ansible.builtin.debug:
        msg: >-
          total={{ collected_results | length }},
          ok={{ collected_results | selectattr('status', 'equalto', 'ok') | list | length }},
          failed={{ collected_results | selectattr('status', 'equalto', 'failed') | list | length }},
          unknown={{ collected_results | selectattr('status', 'equalto', 'unknown') | list | length }}
      run_once: true
      delegate_to: localhost

    - name: Fail when any host is not successful
      ansible.builtin.fail:
        msg: "Failed or unknown hosts found; inspect hostname-results.json"
      when: collected_results | selectattr('status', 'ne', 'ok') | list | length > 0
      run_once: true
      delegate_to: localhost
```

在安装了 Ansible、可以访问目标的控制节点上运行：

```bash
ansible-playbook -i inventory.ini collect-hostnames.yml --syntax-check
ansible-playbook -i inventory.ini collect-hostnames.yml -f 10
cat hostname-results.json
```

`--syntax-check` 只检查 playbook 的语法，不测试 SSH 或远端执行。正式运行时，`-f 10` 最多允许 10 个 worker 并发执行；文件写在控制节点的 playbook 目录，每次运行会覆盖同名文件，请在生产环境为每次运行选择独立目录或文件名并妥善归档。

### 汇总文件写在哪里，为什么会被覆盖？

Playbook 中负责写入文件的是这几项：

```yaml
    - name: Save the summary on the controller
      ansible.builtin.copy:
        content: "{{ collected_results | to_nice_json }}\n"
        dest: "{{ playbook_dir }}/hostname-results.json"
        mode: '0600'
      run_once: true
      delegate_to: localhost
```

`delegate_to: localhost` 将写文件的任务交给控制节点。`playbook_dir` 是控制节点上该 playbook 文件所在的目录，不是远端机器的目录，也不一定是运行命令时的当前目录。例如 playbook 在 `/srv/ansible/collect-hostnames.yml`，那么输出就是 `/srv/ansible/hostname-results.json`。

`dest` 每次都指向相同路径；`copy` 会确保该路径的内容与本次生成的 JSON 一致。如果结果变化，就会更新同名文件，而不会自动保留上一份。即使只用 `--limit server2` 重跑，也会用这次选中主机的汇总替换该文件，原来其他主机的结果便不再保存在这个路径中。若多个作业同时写同一文件，结果还可能互相覆盖。

#### 使用独立运行目录

一种不修改 Playbook 的方式是，为每次运行创建新目录，并把 Playbook 复制进去。假设当前目录已有 `inventory.ini` 和 `collect-hostnames.yml`：

```bash
run_id="$(date -u +%Y%m%dT%H%M%SZ)-$(cat /proc/sys/kernel/random/uuid)"
run_dir="$PWD/runs/$run_id"
mkdir -p "$run_dir"
cp collect-hostnames.yml "$run_dir/collect-hostnames.yml"
ansible-playbook -i "$PWD/inventory.ini" "$run_dir/collect-hostnames.yml" -f 10
```

这里 `run_id` 由 UTC 时间和随机 UUID 组成，用来区分并发或短时间内的不同运行；`run_dir` 是该次运行的目录。由于实际执行的 playbook 副本位于这个目录，`playbook_dir` 指向它，结果会写到：

```text
runs/<run_id>/hostname-results.json
```

这种复制方法只适用于此处的独立示例。如果实际项目通过相对路径引用 roles、变量文件、配置或其他 playbook，移动副本可能改变路径解析，甚至找不到依赖。此时应保留原项目结构，为输出路径增加单独的运行目录参数，并在启动前创建目录；AWX 中则应注意执行环境的文件系统可能是临时的。

#### 生产环境要一起保存什么？

建议将运行 ID 与目标主机快照、inventory 来源及版本、playbook 代码版本、参数、逐机结果和最终状态一起归档。结果文件可能包含敏感输出，应限制目录与归档的访问权限，并设置保留和清理策略。`mode: '0600'` 只限制该结果文件的权限，不会自动保护目录、终端输出或归档副本。

汇总只会在 playbook 到达保存任务时生成：若控制进程提前退出，可能没有文件或没有完整结果。要增量保存**已经收到的事件**，可结合后文的 Runner artifacts 或 AWX；它们同样不能保证获得 SSH 中断前尚未回传的远端结果。

### Playbook 从上到下做了什么

Playbook 中的一个 **play** 把目标主机与一组任务关联起来。这个 play 指定 `hosts: labservers`，从 inventory 选择该组；如果命令行还指定了 `--limit`，则进一步限制本次目标。`gather_facts: false` 不在开始时自动采集系统信息，因为这里的查询不需要 facts。`strategy: linear` 让本例按任务顺序推进：目标主机完成当前任务后，才进入下一任务。

#### 用两台机器理解 `vars` 和 `hostvars`

先看完整 Playbook 中的汇总任务。下面与前面的任务相同，目的是结合具体数据从头理解它：

```yaml
    - name: Collect results for selected hosts
      ansible.builtin.set_fact:
        collected_results: "{{ (collected_results | default([])) + [host_result] }}"
      vars:
        result: "{{ hostvars[item].hostname_result | default({}) }}"
        host_result:
          host: "{{ item }}"
          status: >-
            {{ 'unknown' if (result.unreachable | default(false) or result | length == 0)
               else 'failed' if (result.failed | default(false))
               else 'ok' if (result.rc | default(-1) | int == 0)
               else 'failed' }}
          rc: "{{ result.rc | default(none) }}"
          stdout: "{{ result.stdout | default('') }}"
          stderr: "{{ result.stderr | default('') }}"
          message: "{{ result.msg | default('') }}"
      loop: "{{ ansible_play_hosts_all }}"
      loop_control:
        label: "{{ item }}"
      run_once: true
      delegate_to: localhost
      no_log: true
```

**任务开始前**，假设 inventory 中本次选中了 `server1` 和 `server2`。前一个任务分别通过 SSH 执行 `hostname`：`server1` 成功，`server2` 连接失败。`register: hostname_result` 将各自的返回结果记录在对应主机的变量上下文中。下面是为了讲解而简化的数据，并不是 Ansible 的固定输出：

```text
hostvars
├── server1.hostname_result: {rc: 0, stdout: "server1", ...}
└── server2.hostname_result: {unreachable: true, msg: "...", ...}
```

`hostvars` 是 Ansible 的内置特殊变量，可按 inventory 主机名访问 Ansible 已知的主机变量。读取它不会重新连接远端，也不会自动采集 facts。

**Ansible 如何开始循环？** `ansible_play_hosts_all` 在此例中包含 `server1` 和 `server2`。`run_once: true` 让该任务在当前批次只执行一次，`delegate_to: localhost` 将它委派给控制节点；任务内部的 `loop` 再依次处理两台主机。下面假设遍历顺序先 `server1` 再 `server2`，实际应以本次 inventory 的顺序为准。

**第一轮：`item = server1`。** Ansible 处理前一个任务返回的数据。为了便于观察，假设 `hostvars['server1'].hostname_result` 的内容简化为：

```json
{"rc": 0, "stdout": "server1"}
```

首先，`vars` 中的 `result: "{{ hostvars[item].hostname_result | default({}) }}"` 用当前的 `item` 读取 `server1` 的结果。因此本轮 `result` 就是上面的字典。接下来，Ansible 根据 `host_result` 的定义逐个构造字段：

```yaml
        host_result:
          host: "{{ item }}"
          status: >-
            {{ 'unknown' if (result.unreachable | default(false) or result | length == 0)
               else 'failed' if (result.failed | default(false))
               else 'ok' if (result.rc | default(-1) | int == 0)
               else 'failed' }}
          rc: "{{ result.rc | default(none) }}"
          stdout: "{{ result.stdout | default('') }}"
          stderr: "{{ result.stderr | default('') }}"
          message: "{{ result.msg | default('') }}"
```

`host: "{{ item }}"` 使用当前循环值，得到 `"host": "server1"`。

`status` 从上到下判断：结果中没有 `unreachable`，`default(false)` 得到 `false`；结果字典也不是空的，所以不选 `unknown`。结果没有 `failed`，默认也是 `false`，所以不选前面的 `failed`。接着 `result.rc` 是 `0`，满足 `int == 0`，因此得到 `"status": "ok"`。如果 `rc` 不存在，判断会使用 `-1`，不会误判为 `ok`。

`rc` 使用 `result.rc | default(none)`：本例 `result.rc` 存在且为 `0`，所以得到 `"rc": 0`。`stdout` 同理，从 `result.stdout` 得到 `"stdout": "server1"`。

`stderr` 使用 `result.stderr | default('')`：示例结果没有 `stderr`，因此得到空字符串 `"stderr": ""`。`message` 从 `result.msg` 读取；示例没有 `msg`，所以同样得到 `"message": ""`。这里 `message` 是我们自定义的汇总字段名，它读取的是 Ansible 结果中的 `msg`。

至此 `host_result` 是一条字典记录。`set_fact` 中的 `collected_results | default([])` 在第一轮提供空列表，`+ [host_result]` 把这条记录追加进去，所以第一轮结束后 `collected_results` 是：

```json
[{"host": "server1", "status": "ok", "rc": 0, "stdout": "server1", "stderr": "", "message": ""}]
```

**第二轮：`item = server2`。** `result` 改为读取 `hostvars['server2'].hostname_result`。假设其中 `unreachable: true`，状态判断的第一项成立，`status` 被设为 `unknown`；由于连接失败时没有命令退出码，`rc | default(none)` 得到 `null`，错误说明从 `msg` 保存到 `message`。`set_fact` 读取上一轮的列表，再追加这一条记录。循环结束后，列表示意如下：

```json
[
  {"host": "server1", "status": "ok", "rc": 0, "stdout": "server1", "stderr": "", "message": ""},
  {"host": "server2", "status": "unknown", "rc": null, "stdout": "", "stderr": "", "message": "SSH connection failed"}
]
```

如果某台主机没有 `hostname_result`，`default({})` 会提供空字典，状态同样是 `unknown`。如果模块返回 `failed: true`，状态是 `failed`；否则 `rc` 为 0 才是 `ok`，缺失 `rc` 在判断中用 `-1`，不会误判成功。`status: >-` 中的 `>-` 只是 YAML 折叠多行字符串的写法。

**循环结束后**，默认情况下 `set_fact` 创建的变量关联到执行 `run_once` 任务的原始主机上下文；在本例的单批次 `linear` 策略下，后续 `run_once` 任务使用该列表。`copy` 把它写入 JSON，`debug` 显示总数 2、成功 1、未知 1，最后 `fail` 因存在非 `ok` 记录而使作业失败。`loop_control.label` 设置循环项显示标签，但此任务的 `no_log: true` 会隐藏详细输出；它不保护其他任务的输出或生成的 JSON。

第一个任务使用 `ansible.builtin.command: hostname`。控制节点调度任务，通过 SSH 在每台目标主机执行模块；模块运行 `hostname`，收集退出码和输出并将结果回传。`changed_when: false` 告诉 Ansible：这是只读查询，不应将它记为系统发生变更。它只影响变更状态，**不会把失败改为成功**。

#### `command: hostname` 具体如何执行？

```text
控制节点                              目标 Linux 主机
Playbook -> Ansible SSH 客户端  --->  sshd -> 远端命令环境 -> Python 模块进程
                                                              |
                                                              v
                                                       hostname 子进程
                                                       stdout / stderr / rc
                                                              |
回调显示 / register 保存         <---  SSH <--- 模块封装的 JSON 结果
```

1. **解析任务**：控制节点读取 YAML，识别模块 `ansible.builtin.command`，把 `hostname` 作为该模块的命令参数。Ansible 为每台选中的主机独立调度任务。
2. **通过 SSH 启动模块**：SSH 客户端连接目标 `sshd`，认证后以远端用户身份运行 Ansible 准备的模块代码。常见方式是传送到远端临时目录并运行；启用 pipelining 时，许多模块可以通过管道提供。多数 POSIX 模块需要目标机的 Python。SSH 和 Ansible 启动模块的过程中，远端登录 shell 或其他命令包装可能参与；这与下面的**目标命令不交给 shell 解析**是不同的两层。
3. **解析参数**：远端 `command` 模块接收 `hostname`。对于这种自由形式的命令字符串，模块按类似 shell 的引用规则拆分参数；这里得到的参数列表概念上为 `["hostname"]`。复杂参数可用 `argv` 列表明确指定，避免手写字符串的拆分歧义。
4. **创建目标进程**：模块使用 Python 的进程执行机制，以参数列表启动 `hostname`，而不是把 `hostname` 作为字符串交给 `/bin/sh -c` 解释。由于这里没有指定斜杠，系统会依据远端进程的 `PATH` 查找可执行文件；找不到时返回错误。可执行文件路径、权限和环境以远端为准，而非控制节点。
5. **收集并回传**：模块等待目标进程结束，收集标准输出、标准错误和退出码，封装成模块结果 JSON，通过 SSH 返回控制节点；`register` 将解析后的结果保存为该主机的 `hostname_result`。

概念上，关键区别如下；这不是 Ansible 实际生成的完整 SSH 命令：

```text
command: Python 启动 ["hostname"]          -> hostname 进程
shell:   Python 启动 ["/bin/sh", "-c", ...] -> shell 再解释命令
```

因此 `command: echo hello | wc -c` 不会创建管道：`|` 和后面的文字会作为参数传给 `echo`。如果确实需要管道，可使用 `shell`：

```yaml
- name: Count hostname characters
  ansible.builtin.shell: hostname | wc -c
  register: hostname_count
  changed_when: false
```

`shell` 通常通过远端 `/bin/sh` 解释命令，应谨慎处理变量和不可信输入；优先使用 `command` 的 `argv`，或在必须使用 shell 时对变量正确引用。注意“不经过 shell”不等于绝不展开变量：从 ansible-core 2.16 开始，`command` 默认可由 Python 展开参数中的 `$HOME` 等环境变量；可通过 `expand_argument_vars: false` 关闭，未匹配变量的处理也不同于 shell。具体版本行为参见 [command 模块文档](https://docs.ansible.com/projects/ansible/latest/collections/ansible/builtin/command_module.html)和[模块源码](https://github.com/ansible/ansible/blob/devel/lib/ansible/modules/command.py)。

`no_log: true` 避免汇总循环把逐机结果逐条显示在 Ansible 日志里；它不加密数据，也不会自动隐藏前面命令任务的输出或最终 JSON 文件。真实敏感任务应对产生敏感信息的任务使用 `no_log`，并控制输出文件、AWX/Runner artifacts 和其他日志的访问权限。

汇总结束后，`copy` 任务也只运行一次，并委派给 `localhost`。`to_nice_json` 把列表序列化成便于阅读的 JSON；`dest` 使用 `playbook_dir`，因此文件位于**控制节点**的 playbook 目录，不在 5000 台目标机上。`mode: '0600'` 限制新建文件的访问权限。随后 `debug` 通过 `selectattr` 按 `status` 计数，最后的 `fail` 在存在非 `ok` 记录时将运行标为失败。

例如，假设一台成功、一台命令失败、一台连接中断，文件可能包含：

```json
[
  {"host": "server1", "status": "ok", "rc": 0, "stdout": "server1", "stderr": "", "message": ""},
  {"host": "server2", "status": "failed", "rc": 1, "stdout": "", "stderr": "example error", "message": "non-zero return code"},
  {"host": "server3", "status": "unknown", "rc": null, "stdout": "", "stderr": "", "message": "SSH connection failed"}
]
```

这只是说明格式的假设输出：示例 inventory 需要先加入 `server3`；真实错误信息和字段内容取决于故障。控制台分类数量将是成功 1、失败 1、未知 1，汇总保存后最终任务使 playbook 返回非零状态。

### 命令如何返回、错误如何分类

`command` 模块在远端运行 `hostname`，将输出、退出码等放入模块结果，经 SSH 返回控制节点。`register` 将该结果保存为每台主机自己的 `hostname_result`；`hostvars[item]` 从控制节点读取对应主机在本次运行中的结果。

- **成功**：收到结果且 `rc=0`，记为 `ok`。
- **执行失败**：例如命令返回非零或模块执行报错，记为 `failed`。`ignore_errors` 让示例继续收集其他主机，不代表失败被修复。
- **连接不可达或没有结果**：记为 `unknown`。SSH 中断可能发生在远端命令启动前或启动后，不能从缺少结果推断命令是否执行。`ignore_unreachable` 使本例能够继续到汇总步骤；它不是重试机制。

示例先用 `copy` 保存结果，再通过 `fail` 让有异常的运行返回非零状态。`PLAY RECAP` 也会按主机显示 Ansible 统计，但被忽略的错误与最终自定义状态应结合 JSON 阅读。语法错误、控制节点崩溃、所有主机在汇总前被中断等情况，仍可能根本不会生成汇总；需要使用 Runner/AWX 增量保存已收到的事件，并把目标清单与结果取差集。

这个例子故意不设置 `serial`：`run_once` 在使用 `serial` 时会在**每一批**运行，直接照搬会产生不完整或重复的汇总。对于 5000 台，应按区域拆分作业、分别保存结果，再在外部按作业 ID 和目标快照聚合；不要让所有远端主机并发写同一个控制端文件。使用 `--limit` 时，本示例汇总本次 play 中选中的主机，而不是整个 inventory。

非零退出码只是这个示例的失败判定：实际任务可能需要 `failed_when` 定义业务成功条件，或者使用 `block`/`rescue` 做补救。`rescue` 不处理不可达主机或无效任务定义；对有副作用的任务，断线后先核对状态，不能无条件重试。[Ansible 错误处理](https://docs.ansible.com/projects/ansible/latest/playbook_guide/playbooks_error_handling.html)、[block 与 rescue](https://docs.ansible.com/projects/ansible/latest/playbook_guide/playbooks_blocks.html)

## 多台主机如何安排任务

默认 `linear` 策略按批次推进：当前任务在该批主机上完成后，再进入下一任务；默认并发数通常为 5，可用 `-f` 调整。例如 10 台主机、`-f 2` 时，当前任务最多同时在两台上运行，其余等待空闲 worker。`serial` 控制每批主机数量，`throttle` 可进一步限制某个任务的并发；`strategy: free` 则允许快的主机先执行后续任务。实际时序还会受失败、跳过和任务配置影响。[执行策略文档](https://docs.ansible.com/projects/ansible/latest/playbook_guide/playbooks_strategies.html)

## 大规模主机：连接数、资源和调度

主机总数不等于同时建立的 SSH 连接数。Ansible 通常按 `forks` 限制同时执行任务的 worker；例如 1,000 台主机、`-f 20` 不意味着一次建立 1,000 条正在执行任务的连接。不过 SSH 连接复用的持久连接可能在任务结束后继续存活，多个并发作业、跳板机、其他客户端和文件传输也会消耗资源，因此不能把 `forks` 当成 socket 总数的精确上限。

可能遇到的瓶颈包括控制节点每进程或系统的文件描述符、进程和内存、CPU、临时目录与磁盘，控制端到目标或跳板机的网络、NAT 连接跟踪和源端口，以及目标或跳板机的 SSH 服务限制。并发握手过多可能触发服务端 `MaxStartups`（未认证连接）；`MaxSessions` 则限制一条连接上同时打开的会话，二者不是同一个限制。`ControlPersist` 可减少对同一目标反复握手，但连接会占用资源，且无法把到不同目标的连接合并成一条。[OpenSSH 服务端配置](https://man.openbsd.org/sshd_config.5)

在实际承载 Ansible 的 Linux 控制节点上，先测量，再逐步调整：

```bash
ulimit -n                         # 当前 shell 的每进程文件描述符软限制
cat /proc/sys/fs/file-nr          # 系统文件句柄使用情况
ss -s                             # socket 状态汇总
ss -tan state established '( dport = :22 )'  # 到目标 22 端口的已建立 TCP 连接
ansible-config dump --only-changed # 查看实际覆盖的 Ansible 配置
```

`ulimit` 必须在实际启动 Ansible 的同一服务或容器环境中检查；启动器的 systemd 限制、容器和硬限制也可能不同。`ss` 示例只统计目标端口为 22 的连接，不包含其他端口、跳板后的连接或其他状态。定位特定进程可查看 `/proc/<PID>/fd`，并结合 CPU、内存、磁盘、网络及跳板机指标。针对证据调整限制，不要仅提高 `ulimit` 就假定问题解决。

先在小批主机上压测，从较低并发开始，例如：

```bash
ansible-playbook -i inventory.ini collect-hostnames.yml -f 10
```

再根据连接失败率、任务耗时与资源使用逐步调整；`10` 只是示例，不是通用最优值。对于有风险的变更，在 playbook 中控制批次与任务并发：

```yaml
- name: Check hosts in batches
  hosts: labservers
  gather_facts: false
  serial: 20
  tasks:
    - name: Query hostname
      ansible.builtin.command: hostname
      changed_when: false
      throttle: 5
```

这里每批最多处理 20 台，该任务最多同时在 5 台上执行；实际并发还受 `forks` 限制。`serial` 是批次边界，不是完整的全局限速器；多个独立作业同时运行时仍需在作业调度层控制总并发。`throttle` 只能降低并发，不能超过 `forks` 或批次限制。

启用或检查 SSH 复用及 pipelining 可能减少重复连接或传输开销，但不会保证断线恢复；pipelining 与某些 sudo 配置可能冲突。生产中应先在代表性环境测试，并保留主机密钥检查。SSH keepalive 可帮助检测失效连接，也可能减少部分空闲连接被中间设备回收，但不是可靠性保证。

### 超过单控制节点容量时

按区域或主机组拆分 inventory 和作业，将不同批次交给多个执行节点，可分散 SSH 连接、CPU 和网络压力；Ansible Automation Platform 等调度平台可提供执行节点和集中作业管理。自建多个控制节点也可以，但必须自行解决作业分片、排队、凭据与结果集中、互斥和故障恢复。避免两个作业同时修改同一主机或共享资源；定义所有权、锁或串行队列。多个执行节点不会自动消除共享跳板机、NAT、目标服务和后端存储的瓶颈。

## SSH 中断后，任务到底执行了吗？

普通同步任务的结果依靠连接返回。如果连接在命令启动后、结果被控制端收到之前中断，可能出现多种情况：命令没有启动；进程被终止；命令仍在运行；命令已经成功或部分修改了系统，但结果丢失。仅凭 `UNREACHABLE` 或没有返回结果，不能判断是哪一种，也不能认为没有发生修改。

因此恢复流程应当是：

1. **保存已收到的事件和目标清单**，将没有明确最终结果的主机标为“状态未知”，不要直接标记为失败或成功。
2. **恢复连接并检查实际状态**：例如查看服务状态、目标文件、应用日志或远端作业状态。对于只读命令，确认没有副作用后可重新运行。
3. **决定是否重试**：优先使用能检查和收敛目标状态的幂等模块；对重启、发送通知、数据库迁移或其他非幂等操作，需要业务级唯一操作 ID、去重或明确的状态检查，不能盲目重试。连接错误重试也不能保证任务恰好执行一次。
4. **只针对需恢复的主机重新执行**：例如用 `--limit server2,server3` 或准备单独的恢复清单。重新运行 playbook 默认从头执行选定任务，不会自动从上次中断位置恢复；要设计可安全重入的步骤，并核对依赖。

`meta: clear_host_errors` 可在 playbook 中重新激活此前标记为不可达的主机，以便后续 play 尝试连接，但它不会重放丢失的任务，也无法判断远端是否已执行。`until`/`retries` 适合对有明确成功条件且可安全重复的操作做有限重试；要避免对有副作用的未知结果自动重试。[错误处理文档](https://docs.ansible.com/projects/ansible/latest/playbook_guide/playbooks_error_handling.html)

### 失败处理与重试示例

先区分三种情况：命令已执行但返回非零通常是任务失败；SSH 无法连接或连接中断通常是不可达；语法错误或控制进程崩溃可能导致任务根本没有被调度。`ignore_errors` 只让普通任务失败后继续，不涵盖不可达；`ignore_unreachable` 可让 play 继续处理不可达主机，但两者都不会修复问题或自动重试。

对于**可以安全重复**的只读检查，可以设置有限次数和间隔。例如，以下独立 playbook 等待 `/tmp/ready` 文件出现；`test` 返回零表示文件存在，非零表示不存在或检查失败：

```yaml
---
- name: Wait for a readiness marker
  hosts: labservers
  gather_facts: false
  tasks:
    - name: Check the marker with bounded retries
      ansible.builtin.command: test -f /tmp/ready
      register: marker_result
      changed_when: false
      until: marker_result.rc == 0
      retries: 5
      delay: 10
```

保存为 `check-ready.yml`，运行 `ansible-playbook -i inventory.ini check-ready.yml -f 10`。`register` 保存本次尝试的结果，`until` 检查是否达到成功条件；未满足时 Ansible 按 `delay` 秒间隔重试，最多重试次数由 `retries` 指定。成功后停止重试，耗尽重试后该主机的任务失败；其他主机仍可继续。`test -f` 把不存在和某些访问问题都表现为非零，实际排障应检查权限和错误信息。此例不会自动恢复 SSH 不可达，也不应把它作为所有连接错误的通用重试方案。

这个重试 playbook 各项的含义：

例如文件尚不存在时，`test -f /tmp/ready` 返回非零，`marker_result.rc == 0` 为假，Ansible 等待 10 秒再尝试；文件出现后返回 0，检查便停止。`changed_when: false` 将检查标为只读。`retries: 5` 和 `delay: 10` 限制重试次数与间隔，耗尽后任务失败；这些设置不会自动恢复不可达的 SSH 连接。

对于普通任务失败后的补救，可以使用 `block` / `rescue`；但不可达主机和无效任务定义不会触发 `rescue`。补救完成后如果仍要让作业明确失败，可在 `rescue` 中显式使用 `ansible.builtin.fail`。不要用 `ignore_errors` 静默掩盖必须处理的错误。

一次批量作业结束后，可从汇总 JSON 中人工核对 `failed` 和 `unknown`，排除认证、权限、命令及网络问题，再针对已确认安全的目标运行：

```bash
ansible-playbook -i inventory.ini collect-hostnames.yml --limit 'server2,server3' -f 2
```

这里的主机名是示例，应替换为已核对的目标；`--limit` 会从 playbook 开头重新执行这些主机的任务，不会从断点继续。此前汇总文件会被覆盖，实际运行前应将原始结果归档或使用独立运行目录。对于非幂等任务及连接中断后的未知结果，必须先检查远端实际状态，使用业务操作 ID 或去重机制；不要直接执行上面的重跑命令。

### 长任务和异步任务

Ansible 的 `async` 和 `poll: 0` 可以先启动适合异步运行的任务，再用返回的 `ansible_job_id` 和 `ansible.builtin.async_status` 查询。其状态通常缓存在受管节点的 `~/.ansible_async/`；`poll: 0` 不会自动清理缓存，可在确认结果已保存后用 `async_status` 的 `mode: cleanup` 清理。

它只缓解“控制端不必一直等待”的问题：控制端必须先成功收到并持久化 job ID；如果启动后、ID 返回前断线，仍存在任务是否启动的不确定性。远端重启、缓存清理、权限变化或作业超时也可能使结果不可恢复。异步方式不适合所有模块，也不提供通用的断点续跑或恰好一次执行。对于关键长任务，应使用能按业务 ID 查询状态并持久化结果的作业系统，再由 Ansible 提交和查询。[异步任务文档](https://docs.ansible.com/projects/ansible/latest/playbook_guide/playbooks_async.html)

## 如何保存中间结果

`register` 方便在同一次 playbook 运行中使用每台主机的结果，但它不是可靠的持久化检查点；控制进程退出后不能依赖它恢复。普通模块通常在任务结束后才返回完整结果，所以即使保存控制端日志，也不能保证拿到一条尚未结束任务的实时输出。

简单场景可配置 `log_path` 保存控制端日志；需要按作业、主机和任务分析时，可使用 Ansible Runner 的 artifacts。Runner 随事件到达逐步写入 `job_events` JSON 和 `stdout`，作业结束后还记录 `status` 和 `rc`。例如，已安装 `ansible-runner` 的控制节点可以使用以下布局：

```text
runner-data/
├── inventory/
│   └── hosts          # inventory.ini 的内容
└── project/
    └── collect-hostnames.yml   # 前面的 playbook
```

```bash
ansible-runner run runner-data -p collect-hostnames.yml --ident demo-001
```

在 `runner-data/artifacts/demo-001/` 中检查 `stdout`、`job_events/`、`status` 和 `rc`。为每次运行使用唯一 ID；结合事件中的任务、主机和状态建立执行记录。Runner 保存的是**已经到达控制端的事件**，并不保证断电时所有数据已持久落盘，也无法恢复尚未回传的远端输出；控制节点故障时应把 artifacts 放在适当的持久存储上并按需集中归档。日志和事件可能包含敏感数据，应限制访问、设置保留策略，并对敏感任务使用 `no_log: true`。[Runner artifacts 文档](https://docs.ansible.com/projects/runner/en/latest/intro/)

需要断线后仍可查看长任务进度时，应让远端程序把进度和结果写入可持久化的日志或作业存储，并以唯一 ID 查询；Ansible 负责启动和收集。这样仍需设计权限、清理、重复提交及远端故障处理。

## 与传统 SSH 登录比较

| 方面 | 手动 SSH 登录 | Ansible 默认 SSH 模式 |
| --- | --- | --- |
| 连接 | 人通过 SSH 客户端登录，也可执行 `ssh host command` | 控制节点通过 SSH 连接插件调用 SSH 客户端 |
| 执行 | 人在远端 shell 输入命令，或通过 SSH 提交命令 | 根据 inventory 和任务定义调度模块；模块通常在远端执行 |
| 多主机 | 需要逐台操作，或自行编写并行脚本 | 内置主机分组、并发、批次和任务顺序控制 |
| 返回结果 | 通常直接看到文本输出和 SSH/命令退出状态 | 按主机收集模块结构化结果，提供状态和模块字段 |
| 可重复性 | 取决于人的操作或脚本 | playbook 可版本管理、复用；幂等性取决于模块和任务写法 |
| 适用场景 | 交互排障、临时查看 | 批量执行、配置管理、可重复的运维流程 |

两者可以共用 SSH 的认证、网络和主机密钥检查。Ansible 在 SSH 之上增加任务编排与结果处理，并不消除 SSH 权限管理的需要；手动 SSH 也能用脚本实现批量自动化。

## 排查连接和执行问题

先分别验证网络与 SSH 登录，再用 `ansible labservers -i inventory.ini -m ansible.builtin.ping -vvv` 查看连接过程。若是 `UNREACHABLE`，检查地址、端口、主机密钥、认证和网络；若登录成功但模块失败，检查远端 Python、临时目录权限、命令路径及 sudo 配置。详细日志可能包含环境信息，应谨慎分享。

## 5000 台主机的方案选择

以下方案假设目标机允许指定执行节点通过 SSH 连接，并具备所需模块依赖；主机清单来自可信资产系统，按区域、环境和业务分组。前述并发控制、结果保存和断线恢复适用于这些方案。

## 方案一：Ansible SSH 直连

在控制节点直接运行 `ansible` 或 `ansible-playbook`，按 inventory 选择目标并通过 SSH 执行；前面的两台主机示例可直接用于验证这一方案。管理 5000 台时，将 inventory 按区域和业务分组，用 `--limit` 选择批次，使用 `forks`、`serial` 和 `throttle` 约束并发，并按前文持久化事件、识别断线后的未知状态。

单次 playbook 由一个控制节点执行，即便目标有 5000 台，也不必同时连接所有主机；但单节点仍受文件描述符、CPU、网络、跳板机及结果存储限制。按区域部署多个独立控制节点并分片作业可分散压力，需要自行实现全局排队、凭据和结果集中、互斥、恢复及审计。直连适合希望保持组件简单、能够自行维护这些能力的团队；若需要统一的作业入口和权限管理，可以采用下面的 AWX 方案。

## 方案二：AWX + 分区域执行节点

```text
使用者 / API ──> AWX 控制平面 ──> 作业队列与事件 ──> PostgreSQL
                       │
                    Receptor mesh
             ┌─────────┴─────────┐
       区域 A 执行节点组     区域 B 执行节点组
       ansible-playbook       ansible-playbook
          │ SSH                    │ SSH
       目标主机组               目标主机组
```

AWX 提供 inventory、凭据、项目、作业模板、权限和作业记录；执行节点运行 Ansible，通过 SSH 到目标主机。Receptor 是 AWX 节点之间的通信组件，不是装在 5000 台目标机上的 agent。执行环境镜像需包含固定版本的 Ansible、集合和依赖。根据网络位置划分执行节点组，让作业在可访问对应目标的区域执行；跨区连接或跳板机仍需单独计量。

AWX 的调度会为**整个作业**选择可用执行容量，不应假设一次覆盖 5000 台的 playbook 会自动拆分到多个执行节点。若要并行使用多个执行节点，需将目标按区域或分片拆成独立作业，并限制各作业总并发。实例组的容量估算依赖 CPU 和内存，并不能替代对文件描述符、连接数、网络及数据库写入的测量。[AWX 执行节点](https://docs.ansible.com/projects/awx/en/24.6.1/administration/instances.html)、[作业容量](https://docs.ansible.com/projects/awx/en/24.6.1/userguide/jobs.html)

### 一次任务的路径

1. 操作员提交经过授权的作业模板，记录作业 ID、代码版本、参数和目标快照；inventory 分组确定这一批主机。
2. AWX 排队并按实例组选择一个执行节点，执行环境启动 `ansible-playbook`；控制节点通过 mesh 分发工作。
3. Ansible 的 `forks` 决定作业内并发 worker；每个 worker 按需 SSH 登录目标，运行模块并收集结果。`serial` 控制滚动批次，`throttle` 可进一步限制任务并发。
4. 执行节点将作业输出和事件交回 AWX；控制平面处理并写入数据库，用户按作业、任务、主机查看。大输出会增加队列、数据库和网络负担，限制结果体积并设置保留策略。[AWX 性能文档](https://docs.ansible.com/projects/awx/en/24.6.1/administration/performance.html)

### 一个可压测的起点

假设划分为 5 个约 1000 台的区域分片；每个区域配置至少两个可用执行节点以供故障切换，并验证单节点接管时仍满足降级目标。作业按分片提交，各分片先限制一个作业，每个作业 `forks: 20`；全系统理论上最多约 100 个同时工作的 Ansible worker，**实际 SSH 连接数可能更高**，例如复用连接尚未关闭或其他作业正在运行。

如果一台主机某任务平均耗时 5 秒，忽略连接、队列、尾部慢节点等开销，5000 × 5 ÷ 100 ≈ 250 秒只是理想下界，不能作为 SLA。测量 p95/p99 耗时、并发认证峰值、资源及排队时间后再调整。对于变更，额外设置小批次 `serial`，先金丝雀、再逐批扩大；只读查询和高风险写操作使用不同并发预算。

### 可靠性、结果与恢复

- 控制平面、数据库、执行节点和日志存储分别设计备份与恢复；按部署版本验证高可用和恢复流程，不能仅靠增加执行节点实现数据库或控制平面高可用。
- AWX 保存已收到的作业事件；尚未回传的结果仍可能丢失，按前述断线恢复流程检查未知主机。
- 对事件设置访问控制、保留和归档策略，监控数据库和事件处理容量。

### 安全与运维

为 SSH 使用最小权限账户、集中管理短期凭据或密钥轮换、验证主机密钥；限制 sudo 及作业模板权限。资产系统提供主机唯一标识、环境和负责人，并同步下线状态。监控执行节点 CPU、内存、文件描述符、socket、NAT 和跳板机连接、认证失败、队列延迟、任务超时、事件队列及数据库容量。审计应关联操作者、模板、代码版本、目标快照与结果。

## 方案三：Rundeck + SSH

Rundeck 更适合把常见操作包装成可授权、可调度的作业和运行手册；通过节点源确定目标，使用 SSH 节点执行器执行命令或脚本。它也可以调用 Ansible，但此时仍需管理 Ansible 执行容量，且不能假设一次调用自动分布到多个执行节点。

设计时同样分区域或分批调度，限制节点并发，使用外部数据库与持久日志存储，保留逐机执行状态并按故障域部署。Rundeck Community 与商业版在集群、远程执行和日志存储能力及插件上可能不同；采购或实施前，应按**选定版本和许可证**核实集群调度、日志可见性及节点分发能力，不能把商业版集群功能直接当作 Community 标配。[Rundeck 文档](https://docs.rundeck.com/docs/)

| 选择 | 优先场景 | 需要特别设计 |
| --- | --- | --- |
| Ansible SSH 直连 | 组件简单，团队能自行管理作业 | 跨节点分片、排队、结果持久化和审计 |
| AWX + Ansible | 以 playbook、声明式配置和批量收敛为主 | 分片、多作业总并发、事件与数据库容量 |
| Rundeck + SSH | 以运行手册、自助作业、操作流程为主 | 版本对应的集群能力、分发、日志与节点并发 |
| Rundeck 调用 Ansible | 已有运行手册入口，也有成熟 playbook | 避免重复调度与权限模型；清晰指定哪个系统负责记录最终结果 |

## 上线验收

先以 50、500、5000 台逐级测试：覆盖只读、小输出、较大输出、长任务和受控变更；测量时限、连接峰值、错误率和存储增长。演练目标离线、SSH 中断、执行节点故障、控制平面或数据库故障、跳板机饱和及恢复，核对每台目标是否有明确终态或未知状态。验证备份恢复、权限、主机密钥轮换和重复执行安全后再扩大生产范围。
