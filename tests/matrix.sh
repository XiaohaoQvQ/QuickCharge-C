#!/bin/sh
# 机型矩阵（C 版）：同一份 qcmon，在不同 sysfs 布局上的识别结果。
# 原 sim 跑的是 lib/ 里的 shell 实现，随实现一起退役；这里只保留「机型差异」这件事。
set -u
BIN=${1:-/tmp/qcmon_matrix}
BASE=/tmp/qc-matrix
PASS=0
FAIL=0

ok()  { PASS=$((PASS + 1)); printf '  ok   %s\n' "$*"; }
bad() { FAIL=$((FAIL + 1)); printf '  FAIL %s\n' "$*"; }
has() { case "$1" in *"$2"*) ok "$3" ;; *) bad "$3（缺「$2」）" ;; esac; }

BASE_SETUP() {
    rm -rf "$BASE"
    mkdir -p "$BASE/root/sys/class/thermal" \
             "$BASE/root/sys/class/power_supply/battery" \
             "$BASE/root/sys/class/power_supply/usb" \
             "$BASE/root/sys/class/oplus_chg/battery" \
             "$BASE/root/sys/class/backlight/panel0" \
             "$BASE/root/sys/class/graphics/fb0" \
             "$BASE/root/sys/module/oplus_chg/parameters" \
             "$BASE/root/proc" "$BASE/data/run" "$BASE/mod" "$BASE/spoof" "$BASE/bin" "$BASE/adb"
    printf 'id=quickcharge\nname=Quick Charge\nversion=9.9.9-c\nversionCode=9999999\nchannel=c\ndescription=x\n' >"$BASE/mod/module.prop"
    cat >"$BASE/data/state.conf" <<EOF
temp_mode=charge
shell_temp=30
tick=5
log_level=1
hz=off
batt_spoof=off
EOF
    printf 'Charging\n' >"$BASE/root/sys/class/power_supply/battery/status"
    printf '38000\n'    >"$BASE/root/sys/class/power_supply/battery/temp"
    printf '50\n'       >"$BASE/root/sys/class/power_supply/battery/capacity"
    printf '4200000\n'  >"$BASE/root/sys/class/power_supply/battery/voltage_now"
    printf -- '-2000000\n' >"$BASE/root/sys/class/power_supply/battery/current_now"
    printf '0\n'        >"$BASE/root/sys/class/backlight/panel0/actual_brightness"
    printf '0\n'        >"$BASE/root/sys/class/graphics/fb0/blank"
    printf '0\n'        >"$BASE/root/sys/class/oplus_chg/battery/cool_down"
    printf '0\n'        >"$BASE/root/sys/class/oplus_chg/battery/voocchg_ing"
    printf '14\n'       >"$BASE/root/sys/class/oplus_chg/battery/charge_technology"
    printf '0\n'        >"$BASE/root/proc/shell-temp"
    printf '1000.00 900.0\n' >"$BASE/root/proc/uptime"

    # getprop 桩：按 SCEN 返回不同平台
    cat >"$BASE/bin/getprop" <<'EOS'
#!/bin/sh
case "$1" in
  ro.soc.manufacturer) echo "${SCEN_SOCMFR:-Qualcomm}" ;;
  ro.board.platform)   echo "${SCEN_PLAT:-sun}" ;;
  ro.product.model)    echo "${SCEN_MODEL:-PGKM10}" ;;
  ro.build.display.id) echo "TEST_16.0.1" ;;
  ro.build.version.release) echo 16 ;;
  sys.boot_completed)  echo 1 ;;
  *) echo "" ;;
esac
EOS
    chmod +x "$BASE/bin/getprop"
}

z() { echo "$BASE/root/sys/class/thermal/$1"; }
mkz() { mkdir -p "$(z "$1")"; printf '%s\n' "$2" >"$(z "$1")/type"; printf '%s\n' "$3" >"$(z "$1")/temp"; }

RUN() {
    PATH="$BASE/bin:$PATH" SD_DATA="$BASE/data" SD_SYSROOT="$BASE/root" SD_MODDIR="$BASE/mod" \
    SD_SPOOF_DIR="$BASE/spoof" SD_BL="$BASE/root/sys/class/backlight" SD_ADB="$BASE/adb" \
    SD_NO_DAEMON=1 SCEN_SOCMFR="${SCEN_SOCMFR:-Qualcomm}" SCEN_PLAT="${SCEN_PLAT:-sun}" \
    $BIN "$@"
}

echo "[1] qcom + bcc 系（ColorOS 15/16 的 FCC 在 bcc_max）"
BASE_SETUP
mkz thermal_zone0 battery 38000
mkz thermal_zone1 shell_back 33000
mkz thermal_zone2 cpu-0-0 45000
: >"$(z thermal_zone1)/emul_temp"; chmod 644 "$(z thermal_zone1)/emul_temp"
printf '3000000\n' >"$BASE/root/sys/class/power_supply/battery/bcc_max"
printf '3000000\n' >"$BASE/root/sys/class/power_supply/battery/bcc_current"
out=$(RUN check 2>&1)
has "$out" "bcc_" "限流选中 bcc 系节点"
has "$out" "高通" "平台认成高通"
has "$out" "1 芯 · 无依据" "默认单芯"

echo "[2] MTK：输入侧节点优先，候选表 22 条"
BASE_SETUP
SCEN_SOCMFR=MediaTek SCEN_PLAT=mt6895
mkz thermal_zone0 battery 38000
mkz thermal_zone1 shell_back 33000
: >"$(z thermal_zone1)/emul_temp"; chmod 644 "$(z thermal_zone1)/emul_temp"
printf '3000000\n' >"$BASE/root/sys/class/power_supply/battery/constant_charge_current_max"
printf '2000000\n' >"$BASE/root/sys/class/power_supply/battery/input_current_limit"
out=$(SCEN_SOCMFR=MediaTek SCEN_PLAT=mt6895 RUN check 2>&1)
has "$out" "MTK" "平台认成 MTK"
has "$out" "input_current_limit" "MTK 输入侧节点在候选表里"

echo "[3] 双芯：bcc_parms 报 2 芯"
BASE_SETUP
printf '3000000\n' >"$BASE/root/sys/class/power_supply/battery/constant_charge_current_max"
printf '0,2,0\n'    >"$BASE/root/sys/class/oplus_chg/battery/aging_ffc_data"
out=$(RUN check 2>&1)
has "$out" "2 芯" "识别为双芯"

echo "[4] 只有 shell-temp 的老机型：温度改写走 /proc"
BASE_SETUP
mkz thermal_zone0 battery 38000
mkz thermal_zone1 shell_back 33000
# 不给 emul_temp，只给 /proc/shell-temp，且是 name 格式
printf 'shell_front:33000\nshell_frame:33000\nshell_back:33000\n' >"$BASE/root/proc/shell-temp"
out=$(RUN check 2>&1)
has "$out" "温度改写" "认出 shell-temp 通道"
RUN temp static 25 >/dev/null 2>&1
grep -q "shell_front:25000" "$BASE/root/proc/shell-temp" \
    && ok "按 name 格式写入" || bad "name 格式没写对：$(head -1 "$BASE/root/proc/shell-temp")"

echo
echo "结果：通过 $PASS，失败 $FAIL"
[ "$FAIL" -eq 0 ]
