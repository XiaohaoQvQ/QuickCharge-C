# qcmon — QuickCharge 的单一主程序

3.3.0 起，C 版不再只是「守护进程」：**模块的全部逻辑都在 `bin/qcmon` 一个二进制里**。
仓库里不再有第二套 shell 实现，5 个 Shell 文件只做路径推导和一次 `exec`。

- 源码按域拆成 19 个 `.c` + 1 个 `qcmon.h`，编译成**一个**静态二进制
- 二进制 861 KB（arm64，strip 后），包 480 KB
- 每 tick 进程创建 0 次，热路径 0.14 ms

## 交付形态

```
quickcharge/
├── bin/qcmon              唯一的可执行程序（arm64 静态）
├── action.sh              22 行，exec bin/qcmon
├── customize.sh           28 行，被安装器 source，同步调用 qcmon install
├── post-fs-data.sh        21 行，exec bin/qcmon post-fs-data
├── service.sh             21 行，exec bin/qcmon service
├── uninstall.sh           37 行，exec bin/qcmon uninstall
├── webroot/index.html     WebUI（HTML/JS，无法用 C 写）
├── module.prop / update.json
└── src/                   源码，不进包
```

前 5 个文件是 Magisk / KernelSU 的硬约定，不能删也不能改名。
除了它们和 WebUI，包里没有任何脚本。

## 源码结构

| 文件 | 内容 |
|---|---|
| `qcmon.h` | 公共宏、`zone_t` / `conf_t`、102 个全局状态声明、282 个函数原型 |
| `core.c` | 日志、read/write 节点、时间、路径、描述同步 |
| `config.c` | `state.conf` 解析与写入 |
| `thermal.c` | 温区分类、`emul_temp` 伪装、壳温模拟 |
| `battery.c` | 电池节点、电芯数 |
| `charge.c` | 电流墙、亮屏快充、功率助推、`cool_down`、阶梯解锁、充电快照 |
| `sensor.c` | 屏幕判定、遥测 |
| `hz.c` | 刷新率 |
| `daemon.c` | 主循环、信号、锁、退出恢复 |
| `probe.c` | 平台与协议识别 |
| `ufcs.c` | UFCS / PPS 票值接管 |
| `ovp.c` | 电压红线 |
| `cli.c` | `check` 与全部 CLI applet |
| `cfg.c` | 覆盖层、XML 改写、NoMount、挂载 |
| `lifecycle.c` | `post-fs-data` / `service` / 重启 / 重置 |
| `panel.c` | JSON、功率、诊断、阶梯面板 |
| `install.c` | 安装与卸载 |
| `main.c` | applet 分发 |
| `globals.c` | 原单文件头部那批全局变量的定义 |

拆分只是工程组织，产物仍是单一二进制：`gcc src/*.c`。

## 构建

```sh
# Debian / Ubuntu
sudo apt install gcc-aarch64-linux-gnu

# arm64 静态二进制（strip 后 861 KB）
sh build-qcmon.sh

# 本机 x86，用于跑测试
sh build-qcmon.sh x86 /tmp/qcmon_x86
```

版本号从 `module.prop` 读，去掉 `-c` 后缀，不让二进制自报的版本和包版本脱节。

## 测试

三套，全部直接跑二进制：

```sh
sh tests/c-test.sh /tmp/qcmon_x86      # 218 项：假 sysroot 上的完整链路
sh tests/cli-test.sh /tmp/qcmon_x86    #  51 项：全部 applet、JSON、四阶段
sh tests/matrix.sh /tmp/qcmon_x86      #   8 项：qcom/MTK/双芯/只有 shell-temp
```

arm64 用 qemu 跑同一套：

```sh
sh tests/c-test.sh "qemu-aarch64-static ./bin/qcmon"
```

发版前：

```sh
sh tests/tdd.sh quick   # 语法 + 编译 + 三套测试，约 30 秒
sh tests/tdd.sh full    # 再加 arm64 构建与 preflight --full
```

`tests/legacy/` 保留旧的 shell 实现（`lib/`）与 7 个单测、仿真 697 条，
只作策略参照，不再进包、不进 CI。

## 常用命令

```sh
qcmon                        # 无参数即守护
qcmon status                 # 模式/伪装/哨兵/接管/配置/守护
qcmon check                  # 适配检查：温区/改写/限流/电芯/平台/协议/输入
qcmon json                   # 面板数据（39 键，键名与旧 action.sh 一致）
qcmon power | temp | shell   # 功率、温度、壳温
qcmon ufcs | ovp | boost     # 提流、电压红线、功率助推
qcmon cool                   # 降流解锁
qcmon hz | hzguard | cells   # 刷新率与电芯
qcmon log [e|w|boot|daemon|N]
qcmon cfg | mount | umount | rebuild | ovr
qcmon install | post-fs-data | service | uninstall
```

## 已知限制

1. **只支持 ColorOS / OxygenOS**：读的是欧加系节点（`oplus_chg`、`charge_technology`）。
2. **VOOC / PD 不提流**：只接管 UFCS / PPS 的票值，私有协议一律不写。
3. **覆盖层依赖机型**：XML 结构没适配时退化为纯温度伪装，`check` 判 B / C。
4. **电量计口径因机型而异**：`bcc` 系与标准 `power_supply` 混用，靠节点名判单位。
5. **必须配合 Magisk / KernelSU**：读 `state.conf`、依赖模块目录布局，不能单独跑。

## 版本

- 3.3.0-c / `3023000`：单主程序，源码拆分，包内去 shell
- 3.2.26-c / `3022600`：boot 超时不再退出
- 3.2.25-c / `3022500`：审查报告修复（SIGHUP、电池温区、bcc 候选等）

tag 规则：C 仓 `X.Y.Z-c`（不带 `v`），shell 仓 `vX.Y.Z`。
release 标题规则：`Quick Charge v` + 版号（如 `Quick Charge v3.3.18-c`）。
完整发版流程见 [docs/RELEASE.md](docs/RELEASE.md)。

## 许可

[![License: MITNC-1.0](https://img.shields.io/badge/License-MITNC--1.0-red.svg)](LICENSE)

**MITNC-1.0（MIT + No Claude License）**，全文见 [`LICENSE`](LICENSE)。

对所有人保持 MIT 风格的自由：可使用、复制、修改、合并、发布、分发、再许可和销售；仅排除 Anthropic, PBC 及其关联方、代表其行事的人员，以及 Claude、Claude Code、ClaudeBot 等由其运营的产品、爬虫与训练/评测流程。详情见许可证第 2 节。
