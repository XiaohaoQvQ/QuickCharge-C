# Quick Charge v3.2.23-c

> 迁移第四阶段：shell 只剩 5 个入口 trampoline，运行期逻辑全部在 `bin/qcmon`。
> 业务行为与 shell 版 `3.2.23` 同源，版本号仍按奇偶分离（shell 3022301 / C 3022300），
> 互不覆盖。

## 这一版做了什么

前三个阶段把守护热路径、UFCS、配置注入搬进了 C，但 `action.sh`（673 行）、
`customize.sh`（215 行）、`post-fs-data.sh`（132 行）、`service.sh`（364 行）、
`uninstall.sh`（194 行）仍是完整 shell 实现——开机和安装阶段仍要 fork 上百次。
这一版把它们全部收编：

| 原来的脚本 | 现在的入口 | C 侧实现 |
|---|---|---|
| `customize.sh` | 28 行，保留 Magisk 变量 + 一次调用 | `qcmon install`：机型/依赖检查、默认值、defrev 迁移、覆盖层生成、NoMount 镜像、Q 群 |
| `post-fs-data.sh` | 21 行 `exec` | `qcmon post-fs-data`：boot 计数、安全模式、指纹判定、生成/挂载、`phase.pfs` 逐段落痕 |
| `service.sh` | 21 行 `exec` | `qcmon service`：日志归属判定、pfs 状态检查、状态恢复、拉起守护、等 `boot_completed` |
| `uninstall.sh` | 37 行 `exec` | `qcmon uninstall`：停守护、卸挂载、撤 UFCS 票、还原 cool_down/阶梯限流/刷新率/屏幕参数、删数据目录 |
| `action.sh` | 22 行 `exec` | 全部 CLI 子命令 |

> `customize.sh` 是被 Magisk installer `source` 的，不能 `exec`（会把安装器进程换掉），
> 所以它保留 `SKIPMOUNT/POSTFSDATA/LATESTARTSERVICE` 三个变量和一次同步调用。

## 新增 applet

```
qcmon json / power / status / check / probe / zones / tiers / diag / env
qcmon temp / shell / base / core / noncore / batt
qcmon unlock / cool / ufcs / hz / hzguard / pscale / cells / level
qcmon mount / umount / rebuild / overrides / cfg / restart / reboot-safe / reset
qcmon get / set / log / snap / chg / sensor / menu / once / bench
qcmon install / post-fs-data / service / uninstall
```

`json` 输出 39 个字段，键名与旧版 `action.sh json` 完全一致，WebUI 无需改动；
`power` 输出 `ma/mv/w/wr/status/cap/temp/cells/cells_src/src/plat`。

## 与 shell 版的行为差异

1. **安装期输出**用 `printf` 代替 Magisk 的 `ui_print`，内容相同；不支持机型时
   打印原因并返回 1。
2. **依赖检查**用 `command -v mount/umount/sed/awk`，与 shell 版一致。
3. **卸载**的还原顺序固定为：停守护 → 卸挂载 → 清 emul_temp → 撤票 → 清伪装目录
   → 还原刷新率/帧率 → `cool_down` → 阶梯限流 → 屏幕参数 → 删数据目录。
   每一项都只在「值仍是我们写的」时还原，驱动自己改过的不覆盖。

## 验证

- `tests/c-test.sh`：175 项，全过。
- `tests/cli-test.sh`（新增）：51 项，覆盖 CLI 全集、JSON 结构、四个阶段入口、
  安全模式与卸载还原。
- 单元测试：190 项（`chg-unit` 77、`cool-unit` 28、`state-unit` 18、`mount-unit` 4、
  `zone-rank` 7、`ufcs-unit` 56）。
- `tests/preflight.sh --full`：全绿（含实跑 c-test 与 cli-test）。

## 升级说明

覆盖安装即可。从 3.2.22-c 升级时 `state.conf` 不动；`defrev` 已经是 6，不会重复迁移。
安装完成后重启一次，`post-fs-data` 会按新二进制重挂覆盖层。

`lib/` 目录仍随包发布，但运行期不再被任何入口引用——保留它是为了单测对照
（`chg-unit`/`cool-unit` 等直接 `source lib/qc.sh` 验证策略）。删掉它不会影响功能，
但会让这几个单测失去参照实现。
