# 3.3.21-c

> 与 shell 版 `3.2.47` 同源：MTK 机型读不到电池温度，电池温区伪装失效。

## 现场（PKB110 / MTK mt6991）

`cool_down` 被系统反复设回 3，模块每次写 0 解锁都能见效（2W→4W、8W→14W），
但 1~2 分钟后系统又压回去。日志里 `电池温度 ?℃（电池温区伪装=off）` 是根因线索。

## 根因

`batt_temp_ps` 只查 `power_supply` 下的 `temp`/`uevent`。MTK 机型这些节点都不存在，
电池温度只在热区（`thermal_zone12`，type=battery）。读不到温度 →
`sd_charge_batt_spoof` 提前返回 → 电池温区伪装从未启动 → 系统按真实温度设 `cool_down`。

## 改法

`batt_temp_ps` 末尾退到电池类温区（`pick_batt_zone` + `zone_temp`），
只认 battery 类，拿不到宁可失败也不用主板温度冒充。

## 注意

该日志功率低的主因是 **PD 充电器 18W 上限**（`type=USB_PD`、`imax=2.00A`、
`uf=off vote=0/0`），不是模块。PD 不走 votable，UFCS/PPS 提流不参与。

## 验证

`c-test` 218 项、`cli-test` 51 项、`matrix` 8 项、preflight 全绿。

**版本：3.3.21-c / 3032100**
