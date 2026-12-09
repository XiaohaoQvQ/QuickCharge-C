# 3.3.14-c

> 与 shell 版 `3.2.40` 同源：修正 `charge_technology=14` 的协议判定。

## 问题

真机实测：`tech=14` + `vooc=0` + `vusb 8.7V` + `ibat 7.8A`（约 66W）。
PD 的 9V 档最多 3A，跑不出 7.8A，所以 14 只能是 SVOOC 的 65W 档，
不是我们原来判的「私有档已退 → PD」。

## 改法

`proto_resolve` 第 5 步拆开：

| tech | 判定 |
|---|---|
| 1–13 | vooc（原逻辑） |
| 14 | **vooc（SVOOC）** |
| 15 | **ufcs** |
| ≥16 | pd |

顺序不变：votable 有 active 票时仍然优先，只有没有更硬证据时才按 tech 落。
顺手修了 `access(p)` 判的是被覆盖后的 `voocchg_ing` 路径这个隐患。

## 验证

`c-test` 212 项、`cli-test` 51 项、`matrix` 8 项全绿；协议判定由 shell 侧
`ufcs-unit` 的 3 条新用例覆盖（14/15/16）。

**版本：3.3.14-c / 3031400**
