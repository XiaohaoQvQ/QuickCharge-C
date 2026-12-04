#!/system/bin/sh
# Quick Charge 命令行入口。
# 全部命令由 bin/qcmon 实现（C 单一主程序），这里只做路径推导和一次 exec。
# 保留这个文件是因为 WebUI / 管理器 / 元模块都按 action.sh 调。

MODDIR="${SD_MODDIR:-}"
if [ -z "$MODDIR" ] || [ ! -x "$MODDIR/bin/qcmon" ]; then
    _d=$(cd "${0%/*}" 2>/dev/null && pwd)
    [ -n "$_d" ] && MODDIR=$_d
    [ -n "$MODDIR" ] || MODDIR=/data/adb/modules/quickcharge
fi

if [ ! -x "$MODDIR/bin/qcmon" ]; then
    echo "QC: 找不到 bin/qcmon（${MODDIR:-?}）" >&2
    exit 1
fi

export SD_MODDIR="$MODDIR"
export SD_DATA="${SD_DATA:-/data/adb/quickcharge}"
export MODDIR

exec "$MODDIR/bin/qcmon" "$@"
