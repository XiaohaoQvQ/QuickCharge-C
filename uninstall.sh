#!/system/bin/sh
# Quick Charge 卸载入口。
# 逻辑在 bin/qcmon uninstall：停守护、卸挂载、撤 UFCS 票、清伪装、
# 还原 cool_down / 阶梯限流 / 刷新率 / 屏幕参数，最后删数据目录。

SD_DATA="${SD_DATA:-/data/adb/quickcharge}"
case "$SD_DATA" in ""|/|/data|/data/adb|/data/adb/) SD_DATA=/data/adb/quickcharge ;; esac

MODDIR=""
[ -r "$SD_DATA/moddir" ] && IFS= read -r MODDIR <"$SD_DATA/moddir"
if [ -z "$MODDIR" ] || [ ! -x "$MODDIR/bin/qcmon" ]; then
    MODDIR=$(cd "${0%/*}" 2>/dev/null && pwd)
fi
[ -n "$MODDIR" ] || MODDIR=/data/adb/modules/quickcharge

if [ -x "$MODDIR/bin/qcmon" ]; then
    export SD_DATA
    export SD_MODDIR="$MODDIR"
    export MODDIR
    exec "$MODDIR/bin/qcmon" uninstall
fi

echo "QC: 找不到 bin/qcmon，按保守顺序手工还原关键项" >&2

pid=""
[ -r "$SD_DATA/run/daemon.pid" ] && IFS= read -r pid <"$SD_DATA/run/daemon.pid"
case "$pid" in ''|*[!0-9]*) ;; *) kill -TERM "$pid" 2>/dev/null ;; esac
rm -rf "$SD_DATA/run/daemon.lock" "$SD_DATA/run/daemon.pid" 2>/dev/null

for z in /sys/class/thermal/thermal_zone*; do
    [ -d "$z" ] || continue
    [ -e "$z/emul_temp" ] && printf '0\n' 2>/dev/null >"$z/emul_temp"
    umount -l "$z/temp" 2>/dev/null
done

rm -rf "$SD_DATA" 2>/dev/null
exit 0
