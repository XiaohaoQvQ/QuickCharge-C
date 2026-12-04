# 3.2.25-c

> 与 shell 版 `3.2.25` 同源。版本号仍按奇偶分离（shell 3022501 / C 3022500），互不覆盖。

这一版来自一份外部代码审查，逐条核实后修掉 6 个 major 里成立的 5 个，外加一批 minor。
C 守护是运行期唯一实现，下面每条都直接落在 `src/qcmon.c`。

## 最要紧的一条：改设置会把守护杀掉

`daemon_kick()` 用 `SIGHUP` 通知守护重载，而信号表把 `SIGHUP` 注册成了 `on_term`。
`set_temp()` 末尾还会调 `ensure_daemon()`，它对运行中的守护做的正是 `daemon_kick()`。于是：

1. `shell_emul(t)` 写入新伪装
2. `ensure_daemon()` → SIGHUP → 守护退出
3. `restore_all()` 把刚写进去的伪装还原

实测 `set` 之后守护进程消失，日志写「守护已停止」，重载次数 0。现在 SIGHUP 与 USR1
同为 `on_usr1`，改完配置下一拍 `conf_load()` 生效，守护不动。

## 其余修复

| 项 | 说明 |
|---|---|
| 充电判定单位 | `chg_current` 返回 µA（bcc×1000、`ua_norm`），阈值却写成 `-300` 并注释「单位 mA」；插线停充时会误判，改 `-300000` |
| 电池温区伪装 | 新增 `charge_batt_spoof()`：充电时压到 `min(壳温, 34)`，真值 ≥42℃ 撤销。`batt_sp_guard()` 在 charge 模式早退，不再和它抢 |
| FCC 候选表 | `curr_prepare()` 与 shell 逐条对齐：MTK 5 条在前，补 `bcc_current` / `bcc_max` / `charge_control_limit` / `normal_current_now` 与 oplus、virtual 三条；`scr_fcc_node()` 前缀补 bcc 系。实测只有 `bcc_max` 的机型从「没找到可写的电流节点」变为正常选中 |
| 模块目录检查 | 主循环每拍检查 `module.prop` 是否还在，手动 `rm -rf` 后自行退出 |
| 配置重载 | `conf_load()` 先把配置重置为默认值再读文件，`state.conf` 不存在时不再沿用旧值 |
| 面板非六档 | 设 60 / 96Hz 这类档位时显示「锁 X Hz」，滑块禁用并给出口，不再谎报「不调节」 |

## minor

- `state_set` 按文件实际大小分配（上限 256KB），不再固定 8KB 截断
- `/proc/shell-temp` 探测 idx / name / plain 三种格式，整块写入
- `screen_sample` 的 `fb_blank` 每拍重读，不再首次判暗后永久息屏
- 新增 `hz_boot()`：守护启动时比对 `peak_refresh_rate`，被系统重置就补写
- 电压红线 `ovp_mv` 的 6000mV 边界改为 `>=`（双芯恰好 6000 时按整包折算）
- `scr_learn` 门槛 500 → 2500mA
- `cool_down` 归因日志带电池温度与壳温
- 壳温写入后回读，差超过 2℃ 记 D 级日志（不改判成败，避免把更新延迟当失败）
- 面板：CPU 滑块上限 100、关掉伪装再开回到上次值、汇总改纯文本、探测超时 3s、采样失败有提示

## 测试

- `tests/c-test.sh` **188 项**，x86 与 arm64（qemu）双跑。新增 [27] 设置后守护存活、
  [28] 电池温区伪装与 42℃ 交还、[29] bcc 机型选节点
- `tests/cli-test.sh` 51 项
- 单元 210 项（`chg-unit` 77、`cool-unit` 28、`ovp-unit` 20、`state-unit` 18、
  `mount-unit` 4、`zone-rank` 7、`ufcs-unit` 56）、回归 89 项
- `preflight --full` 全绿

卸载路径这次也复核过：C 仓 `uninstall.sh` 是 trampoline，`app_uninstall()` 第一步
`daemon_stop()` 会按 pid 文件 TERM → 等 3 秒 → KILL，不存在「卸载后 qcmon 还在跑」。
