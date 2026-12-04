#!/system/bin/sh
# Quick Charge 安装入口。
# 所有安装逻辑都在 bin/qcmon install（C 单一主程序），这里只保留 Magisk
# 必须读到的开关变量和一次调用 —— customize.sh 是被 installer source 的，
# 不能 exec，否则会把安装器进程整个换掉。

SKIPMOUNT=true
PROPFILE=false
POSTFSDATA=true
LATESTARTSERVICE=true

MODDIR="${MODPATH:-}"
[ -n "$MODDIR" ] || MODDIR=$(cd "${0%/*}" 2>/dev/null && pwd)
[ -n "$MODDIR" ] || MODDIR=$(pwd)

[ -x "$MODDIR/bin/qcmon" ] || chmod 755 "$MODDIR/bin/qcmon" 2>/dev/null
if [ ! -x "$MODDIR/bin/qcmon" ]; then
    echo "! 找不到可执行的 bin/qcmon，无法安装"
    echo "  当前目录: ${MODDIR:-?}"
    exit 1
fi

export SD_MODDIR="$MODDIR"
export SD_DATA="${SD_DATA:-/data/adb/quickcharge}"
export MODPATH

"$MODDIR/bin/qcmon" install
exit $?
