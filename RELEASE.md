# 3.3.11-c

> 与 shell 版 `3.2.37` 同源：按 3.2.36 的复查报告修复。shell 3023701 / C 3031100。

## 最要紧的：mountinfo 的 root 不是完整路径

3.3.10 的 `mp_owned()` / `umount_module_mounts()` 用 `g_moddir`（`/data/adb/modules/quickcharge`）
匹配 mountinfo 第 4 列。**这一列是「源文件在它所在文件系统内的路径」**：
`/data` 是独立分区时，`/data/adb/modules/quickcharge/x` 的 root 是 `/adb/modules/quickcharge/x`。

只认完整路径的话，真机上一条都匹配不到，兜底卸载会全部跳过、覆盖层卸不掉，
日志还显示「已全部卸载」。

现在统一走 `root_is_ours()`：完整路径和去掉 `/data` 的形态都认，
`umount_module_mounts` 和 `mp_owned` 两处一起改。

## 红线锁存期间亮屏快充仍在写 FCC

`boost_tick` / `boost_hold` 有 `g_ovp_hold` 闸，`scr_tick` 漏了：红线触发时
`scr_release` 还原了 FCC，下一拍 `scr_tick` 又重新接管。现在 `scr_tick` 开头检查。

## `cool.orig` 重启分支写回过期档位

重启后 `now < at` 分支原来调 `cool_restore()`。重启后驱动多半已重置档位，
读到的 0 更可能是系统自己设的。改成只删备份、不写回，日志写明「原值 N 不写回」。

## 其它

- `ovr.try`（覆盖层重建节流）和 `nm.lock`（NoMount 注入锁）补 `now < last`，
  上次开机的计时不再挡住这次
- `thermal.c` 两处注释仍称「真到 42℃ 交还原厂」，与 3.2.30 起的策略不符，已改准
- `docs/BRIGHT-SCREEN.md` 同步：亮屏快充没有温度上限，42℃ 是 UFCS 提流自己的熔断线

## 验证

`c-test` 新增 5 项：红线锁存期间 FCC 不动、解锁后恢复；跨开机 cool 备份
只丢弃不写回、不拉黑。合计 **207 项**；`cli-test` 51、`matrix` 8，全绿。

**版本：3.3.11-c / 3031100**
