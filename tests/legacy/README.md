# legacy —— 3.2.x 的 shell 实现与测试

这里是从仓库根 `lib/` 与 `tests/` 移过来的旧实现：

- `lib/`：3.2.26 的 shell 版本体（`qc.sh` 聚合入口 + `core` / `feat` / `plat` / `thermal` / `cfg` / `ui`）
- `chg-unit.sh`、`cool-unit.sh`、`ovp-unit.sh`、`state-unit.sh`、`mount-unit.sh`、
  `zone-rank.sh`、`ufcs-unit.sh`：跑 `lib/` 的单元测试，合计 210 条
- `regress-3.2.3/4/5.sh`：89 条回归
- `sim/`：697 条仿真

**不再进包、不进 CI**。3.3.0 起运行期只有 `bin/qcmon` 一个程序，这些脚本里的
相对路径（`$SRC/lib/qc.sh`）按原仓库根布局写，移到这里后不保证能直接跑。

保留它们的原因只有一个：同一个策略（`cool_down` 写回、UFCS 接管、温度伪装）
在 shell 与 C 两边的写法可以互相对照。读 `lib/feat/charge.sh` 再看
`src/charge.c`，比读任何文档都快。
