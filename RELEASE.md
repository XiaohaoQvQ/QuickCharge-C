# Quick Charge v3.2.24-c

> 与 shell 版 `3.2.24` 同源：新增电池电压红线。版本号仍按奇偶分离
> （shell 3022401 / C 3022400），互不覆盖。

## 这一版做了什么

补上模块唯一缺的不可逆保护：电池过压。前几版都在"让系统别降速"和"把电流往上顶"，
但没有任何一条逻辑看电池电压。温度有红线（45℃ 不写 `cool_down`、UFCS 超温交还），
电压没有。

| 项 | 值 |
|---|---|
| 软线 | `ovp_mv` 默认 4575 mV，连两拍触发 |
| 硬线 | 4610 mV，单拍立即触发 |
| 重新武装 | 回落到 ≤4200 mV |
| 解锁 | 拔线（`usb/online=0`） |
| 采样 | 2 秒切片，与 `pwr_drop_watch` 同节奏 |

阈值比单芯。2S 整包按 `cells_mode` 折算后再比。

## 触发后只做两件事

1. `uf_release("电压红线")`：撤 UFCS/PPS 电流票
2. `cool_restore()`：还原 `cool_down` 原值

然后写 `run/ovp.hold` 锁存到拔线。锁存期间 `uf_tick()` 与 `cool_tick()` 开头直接返回——
撤了票又马上重夺，等于红线没拉。

**不写 `CHG_DISABLE`。** 那是停充，属于原厂的职责。原厂 CV 在 4.45~4.50V 就开始收流，
真到 4.575V 说明上限是被抬开的（票值、阶梯末档、或我们自己），撤掉抬它的那只手就够了。
自己再补一个停充会和驱动状态机打架，拔线后还可能留下锁存。

## 代码位置

| 位置 | 改动 |
|---|---|
| `src/qcmon.c` | 新增 `ovp_mv()` / `ovp_fire()` / `ovp_tick()`；2 秒切片接入；`uf_tick`/`cool_tick` 加锁存闸；`ovp` applet；`status` 新行；`help` 新行 |
| `lib/feat/charge.sh` | 参考实现同步（`sd_ovp_tick`） |
| `lib/feat/ufcs.sh` | 锁存期间不接管 |
| `lib/core/state.sh` | 新增 `ovp_guard` / `ovp_mv` 两个键 |
| `tests/ovp-unit.sh` | 新增，20 项 |
| `tests/c-test.sh` | 新增 [26] 段 7 项 |

## 验证

- `tests/c-test.sh` 182 项（原 175 + 7），x86 与 arm64（qemu）双跑
- `tests/cli-test.sh` 51 项
- 单元合计 210 项（`ovp-unit` 20、`chg-unit` 77、`cool-unit` 28、`state-unit` 18、`mount-unit` 4、`zone-rank` 7、`ufcs-unit` 56）
- `tests/regress-3.2.3/4/5` 全过
- `preflight --full` 全绿，两仓 `src/qcmon.c`、`lib/`、测试文件逐字节一致

## 与 op13-cvchg 的差异

它用内核 kprobe 直接改投票与阶梯末档，控制精度高，但锁死一款机型和一个内核版本区间。
这一版走的是纯用户态：只在检测到异常时**退出干预**，不做任何"再试一次"的优化。
不加载 `.ko`，不绑内核符号，OTA 后不需要重新验证偏移。
