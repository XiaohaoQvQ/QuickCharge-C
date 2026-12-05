# 测试与 TDD 工作流

3.3.0 起运行期只有 `bin/qcmon` 一份实现，门禁也只剩一层：**编译 + 三套 C 测试**。
没有 shell 单测，也没有跨实现对照——旧的那套在 `tests/legacy/`，仅作策略参照。

## 两层门禁

| 层 | 命令 | 耗时 | 什么时候跑 | 跑什么 |
|---|---|---|---|---|
| 快 | `sh tests/tdd.sh quick` | ~30 s | 每次改代码 | 入口语法 + x86 编译 + c-test 188 + cli-test 51 + matrix 8 |
| 全 | `sh tests/tdd.sh full` | ~3 min | 发版前 | quick + arm64 构建 + arm64 c-test + `preflight --full` |

快层红了就停。全量只在发版时跑。

## 红-绿-重构

```sh
# 1. 先在 c-test 里加断言（会红）
sh tests/c-test.sh /tmp/qcmon_x86   # 确认失败的是预期那条
# 2. 改 src/ 下的实现
sh tests/tdd.sh quick               # 3. 全绿
```

`tests/c-test.sh` 按 `[N] 段落` 组织，新增行为就加一段，段号顺序递增。

## 三套测试的分工

| 套件 | 管什么 | 不管什么 |
|---|---|---|
| `c-test.sh` | 守护热路径：温区、伪装、壳温、cool_down、UFCS、OVP、安装/卸载 | 命令输出格式 |
| `cli-test.sh` | 全部 applet：`status` / `set` / `json` / 四阶段 / 卸载还原 | 热路径时序 |
| `matrix.sh` | 机型差异：qcom bcc、MTK 输入侧、双芯、只有 shell-temp | 业务逻辑 |

三者都直接跑二进制，不依赖 lib。

## 发版预检

`preflight.sh` 检查的是「机器能查的东西」：

- 必需文件、入口是否仍是 trampoline（≤60 行且调 qcmon）
- 源码结构：SIGHUP 必须是重载、`charge_batt_spoof` 在、bcc 候选在、无熔断残留
- 版本号自洽：`module.prop` ↔ `update.json` ↔ `zipUrl` 的 tag
- `--full` 实跑 x86 与 arm64，核对 README 写的用例数

`tests/legacy/` 下的脚本不再进 CI，路径也不保证还能跑——它们记录的是
3.2.x 的 shell 实现，用来对照「同一个策略在两边怎么写」。
