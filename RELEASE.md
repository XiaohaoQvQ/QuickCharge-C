# 3.3.9-c

> 与 shell 版 `3.2.35` 同源：按代码审计报告修复。shell 3023501 / C 3030900。

## 按审计报告修了 12 条

外部审计 16 项（3 个 P1）逐条核对，P1 全部属实。C 侧修了对应的 7 条，
其余在 shell 侧修完后同源同步。

### P1-1：UFCS 退避跨开机残留

`uf_window_ok` 用 `up_ticks()` 记时间戳，重启后归零，`(now - t) >= w` 恒为负：

```c
if (now < t) { unlink(path); return 1; }   /* 上一次开机写的，作废 */
```

覆盖 `ufcs.soft` 与 `ufcs.cool`。

### P1-2：电压红线触发后 boost 仍写 FCC

- `boost_hold()` 开头加 `g_ovp_hold` 闸
- `ovp_fire()` 补 `boost_reset()`（按 `boost.orig` 还原节点）
- 日志改为「已撤票、还原 cool_down 与 FCC」

### P1-3：cool.orig 误还原

C 侧的时间基准本来就是 `up_ticks()`（不是墙钟），`now < atn` 分支是活的；
缺的是 `cool_restore()` 没检查当前值。补上：

```c
/* 只还原我们自己写进去的 0：驱动已经把档位改走就别压回去 */
if (read_int(line, &cur) == 0 && cur == 0) write_str(line, val);
```

### 其余

| 编号 | 处理 |
|---|---|
| P2-5 | 卸载补 `boost_reset()`（助推期间 scr 让位，boost.orig 常是唯一记录） |
| P2-6 | 注释改为「按要求不做自动撤销」 |
| P3-16 | 卸载壳温按现有格式写（名称/单值/通道号），不再固定通道号 |

C 侧本来就没有的问题：`_bt_fail`（局部 `int n`，不跨轮）、32 位溢出
（`long` 是 64 位）、`state_set` 失败返回（早已返回 -1）。

### 没修

P2-7（FCC 候选混入测量型节点）、P3-11（按路径卸载）、P3-12（小读数当 mA）、
P3-13（安装开 Q 群，用户要求保留）——理由同 shell 版。

### 验证

- `c-test` **197 项**全过
- shell 侧新增 `tests/reboot-unit.sh` 19 项，覆盖跨开机残留

**版本：3.3.9-c / 3030900**
