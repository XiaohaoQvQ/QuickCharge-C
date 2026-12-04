#!/system/bin/sh
# Quick Charge post-fs-data 入口。
# 逻辑在 bin/qcmon post-fs-data：开机计数、安全模式、指纹判定、生成与挂载。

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
export SD_PHASE=post-fs-data

exec "$MODDIR/bin/qcmon" post-fs-data
