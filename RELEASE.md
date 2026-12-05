# 3.3.0-c

这一版不修功能，改交付形态：**C 版从「守护进程 + shell 回退」变成单一主程序。**

## 包内不再有第二套实现

3.2.x 的包里同时躺着 `bin/qcmon` 和 `lib/`（6100 行 shell）。运行期早就只走 C，
但 `lib/` 仍然随包发布，体积、审计面、误读风险都白白留着。3.3.0 起：

- 包内**没有 `lib/`**，也没有任何业务脚本
- 5 个 Shell 文件全部是 trampoline：`action.sh` 22 行、`customize.sh` 28 行、
  `post-fs-data.sh` 21 行、`service.sh` 21 行、`uninstall.sh` 37 行
- 它们只做两件事：推导模块路径、`exec bin/qcmon <阶段>`
- 唯一的例外是 `customize.sh`：它被 Magisk 安装器 `source`，`exec` 会换掉安装器进程，
  所以这里用同步调用

## 源码拆成 19 个文件

原来是 8297 行单文件。现在：

| | |
|---|---|
| `src/qcmon.h` | 宏、`zone_t` / `conf_t`、102 个全局状态、282 个函数原型 |
| `src/core.c` `config.c` `thermal.c` `battery.c` `charge.c` | 热路径 |
| `src/sensor.c` `hz.c` `daemon.c` `probe.c` `ufcs.c` `ovp.c` | 传感、刷新率、主循环、识别、提流、红线 |
| `src/cli.c` `cfg.c` `lifecycle.c` `panel.c` `install.c` `main.c` `globals.c` | 命令、覆盖层、阶段入口、面板、安装、分发 |

仍编译成**一个**静态二进制（`gcc src/*.c`），产物与 3.2.26-c 逐字节等价的行为
由 188 项 c-test 验证。

## 测试跟着换轨

| | 之前 | 现在 |
|---|---|---|
| 主门禁 | shell 单测 210 + 回归 89 + 仿真 697 | **c-test 188 + cli-test 51 + matrix 8** |
| 机型覆盖 | 仿真里的 sysfs 矩阵 | `tests/matrix.sh`：qcom bcc / MTK / 双芯 / 只有 shell-temp |
| 旧实现 | 仓库根 `lib/` | `tests/legacy/`，仅参照，不进包不进 CI |

`sh tests/tdd.sh quick` 从「3 秒 shell 单测」变成「30 秒编译 + 三套 C 测试」。
慢一点，但测的是真正会跑的那份代码。

## 验证

- `tests/c-test.sh` 188 项，x86 与 arm64（qemu）双跑
- `tests/cli-test.sh` 51 项
- `tests/matrix.sh` 8 项
- `preflight --full` 全绿
- 拆分前后同一套用例全部通过，没有行为变化

## 升级

直接覆盖安装。3.2.x 的 `state.conf` 全部兼容，不需要迁移。
装完可以 `ls /data/adb/modules/quickcharge` 确认：`lib/` 已经不在了。
