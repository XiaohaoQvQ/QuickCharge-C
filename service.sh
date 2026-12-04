#!/system/bin/sh
# Quick Charge service 入口。
# 逻辑在 bin/qcmon service：日志判定、pfs 状态检查、状态恢复、拉起守护。
# 守护本身仍是同一个二进制（无参数运行）。

MODDIR="${SD_MODDIR:-}"
if [ -z "$MODDIR" ] || [ ! -x "$MODDIR/bin/qcmon" ]; then
    MODDIR=$(cd "${0%/*}" 2>/dev/null && pwd)
    [ -n "$MODDIR" ] || MODDIR=/data/adb/modules/quickcharge
fi

[ -x "$MODDIR/bin/qcmon" ] || {
    echo "QC: 找不到 bin/qcmon（$MODDIR）" >&2
    exit 1
}

export SD_MODDIR="$MODDIR"
export SD_DATA="${SD_DATA:-/data/adb/quickcharge}"
export MODDIR

exec "$MODDIR/bin/qcmon" service
