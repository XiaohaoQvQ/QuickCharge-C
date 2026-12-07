#!/bin/sh
# Quick Charge 发版预检（C 版 · 单主程序）
# 用法：sh tests/preflight.sh [--full] [另一仓路径]
set -u
A=$(cd "$(dirname "$0")/.." && pwd)
B=""
FULL=0
for arg in "$@"; do
    case "$arg" in
        --full) FULL=1 ;;
        --self) ;;
        *) [ -d "$arg" ] && B=$(cd "$arg" && pwd) ;;
    esac
done

PASS=0; FAIL=0
ok()   { PASS=$((PASS+1)); printf '  ok   %s\n' "$*"; }
bad()  { FAIL=$((FAIL+1)); printf '  FAIL %s\n' "$*"; }
chk()  { if [ "$2" = "$3" ]; then ok "$1"; else bad "$1（期望 $3，实际 $2）"; fi; }
chknd() { if [ "$2" = "$3" ]; then ok "$1"; else bad "$1（文档 $2，实跑 $3）"; fi; }
has()  { if grep -q -- "$2" "$3" 2>/dev/null; then ok "$1"; else bad "$1（缺：$2）"; fi; }
nhas() { if grep -q -- "$2" "$3" 2>/dev/null; then bad "$1（不该有：$2）"; else ok "$1"; fi; }
hasq() { if grep -rq -- "$2" "$1" 2>/dev/null; then ok "$3"; else bad "$3（缺：$2）"; fi; }
nhasq(){ if grep -rq -- "$2" "$1" 2>/dev/null; then bad "$3（不该出现：$2）"; else ok "$3"; fi; }
same() { if cmp -s "$1" "$2" 2>/dev/null; then ok "$3"; else bad "$3"; fi; }
n1()   { printf '%s' "$1" | grep -o '[0-9][0-9]*' | head -1; }
line() { grep -m1 -- "$1" "$2" 2>/dev/null; }

echo "== Quick Charge 发版预检（C 版）=="

echo "[1] 必需文件"
for f in module.prop update.json build-qcmon.sh action.sh customize.sh post-fs-data.sh \
         service.sh uninstall.sh bin/qcmon webroot/index.html src/qcmon.h; do
    if [ -e "$A/$f" ]; then ok "存在 $f"; else bad "缺少 $f"; fi
done
_n=$(ls "$A"/src/*.c 2>/dev/null | wc -l | tr -d ' ')
if [ "$_n" -ge 10 ]; then ok "src/ 拆分为 $_n 个 .c"; else bad "src/ 只有 $_n 个 .c"; fi
if [ -d "$A/lib" ]; then bad "仓库根仍有 lib/（运行期已不需要）"; else ok "仓库根无 lib/"; fi

echo "[2] 源码结构（关键行为）"
hasq "$A/src" "拒绝启动" "qcmon 校验 channel"
hasq "$A/src" "降流解锁：cool_down" "写 cool_down 时打解锁日志"
hasq "$A/src" "cool.bad" "有反噬拉黑"
hasq "$A/src" "cool_restore" "有原值还原函数"
nhasq "$A/src" "只记录不写入" "不再声称只读"
hasq "$A/src" "电压红线" "有电压红线"
hasq "$A/src" "ovp_tick()" "切片里跑了 ovp_tick"
nhasq "$A/src" "CHG_DISABLE/force_val" "电压红线不写 CHG_DISABLE"
hasq "$A/src" "charge_batt_spoof" "充电时压电池温区"
has  "C 有功率助推" "boost_tick" "$A/src/charge.c"
has  "C 切片里 boost_hold" "boost_hold()" "$A/src/main.c"
has  "C 主循环 boost_tick" "boost_tick()" "$A/src/daemon.c"
hasq "$A/src" "battery/bcc_max" "电流候选表含 bcc_max"
hasq "$A/src" "screen_tick" "屏幕判定独立成 screen_tick"
hasq "$A/src" "mount_watch();" "守护循环接了 mount_watch"
hasq "$A/src" "daemon.ver" "守护启动时把指纹落盘"
hasq "$A/src" "g_curr_plat" "平台认对后重算候选表"
nhasq "$A/src" "g_curr_orig" "无 curr.orig 死代码"
nhasq "$A/src" "降流解除反噬" "无 3.1.x 的「反噬」注释残留"

# SIGHUP 必须是重载信号
_prev=$(grep -rB1 'sigaction(SIGHUP' "$A/src" 2>/dev/null | head -1)
case "$_prev" in
    *on_usr1*) ok "SIGHUP 注册为重载（不是终止）" ;;
    *) bad "SIGHUP 仍按终止处理：设置类命令会杀守护" ;;
esac

echo "[3] 入口是 trampoline"
for f in action.sh customize.sh post-fs-data.sh service.sh uninstall.sh; do
    _l=$(wc -l <"$A/$f" | tr -d ' ')
    if [ "$_l" -le 60 ]; then ok "$f ${_l} 行"; else bad "$f ${_l} 行，逻辑没进 C"; fi
    if grep -q "bin/qcmon" "$A/$f"; then ok "$f 调 qcmon"; else bad "$f 没调 qcmon"; fi
done

echo "[4] 版本号自洽"
v_prop=$(sed -n 's/^version=//p' "$A/module.prop" | head -1)
vc_prop=$(sed -n 's/^versionCode=//p' "$A/module.prop" | head -1)
v_upd=$(grep -o '"version": *"[^"]*"' "$A/update.json" | sed 's/.*"\([^"]*\)"$/\1/')
vc_upd=$(grep -o '"versionCode": *[0-9]*' "$A/update.json" | grep -o '[0-9]*$')
[ "$v_prop" = "$v_upd" ] && ok "update.json version=$v_upd" || bad "update.json version=$v_upd ≠ module.prop $v_prop"
[ "$vc_prop" = "$vc_upd" ] && ok "update.json versionCode=$vc_upd" || bad "versionCode $vc_upd ≠ $vc_prop"

vcmaj=${v_prop%%.*}; _rest=${v_prop#*.}
vcmin=${_rest%%.*}; vcrev=${_rest#*.}; vcrev=${vcrev%%-*}
vcch=$(sed -n 's/^channel=//p' "$A/module.prop" | head -1)
if [ "$vcch" = c ]; then vcbit=0; else vcbit=1; fi
vc_calc=$(( ${vcmaj:-0} * 1000000 + ${vcmin:-0} * 10000 + ${vcrev:-0} * 100 + vcbit ))
if [ "$vc_calc" -ge 3011001 ]; then
    chk "versionCode 反算（$v_prop → $vc_calc）" "$vc_prop" "$vc_calc"
else
    ok "versionCode 反算跳过：历史编码"
fi

case "$v_prop" in
    *-c) _want_tag="$v_prop" ;;
    *)   _want_tag="v$v_prop" ;;
esac
_zipurl=$(grep -o '"zipUrl": *"[^"]*"' "$A/update.json" | sed 's/.*"\([^"]*\)"$/\1/')
case "$_zipurl" in
    *"/download/$_want_tag/"*) ok "zipUrl tag=$_want_tag" ;;
    *) bad "zipUrl tag 不对：期望 $_want_tag，实际 $_zipurl" ;;
esac

echo "[5] 跨仓比对"
if [ -n "$B" ]; then
    # 两仓从 3.3.0 起架构不同：C 仓是唯一实现，shell 仓保留 lib/ 那条线。
    # 只比仍然共享的资产（WebUI），源码与门禁各自维护。
    same "$A/webroot/index.html" "$B/webroot/index.html" "webroot/index.html 逐字节一致"

else
    ok "单仓模式，跳过跨仓比对"
fi

echo "[6] 实跑"
if [ "$FULL" = 1 ]; then
    X86=/tmp/qc-pf-x86.$$
    if sh "$A/build-qcmon.sh" x86 "$X86" >/dev/null 2>&1; then
        got=$(sh "$A/tests/c-test.sh" "$X86" 2>/dev/null | sed -n 's/^结果：通过 \([0-9][0-9]*\).*/\1/p')
        rm -f "$X86"
        if [ "$vcch" = c ]; then
            want=$(line 'c-test.sh /tmp/qcmon_x86' "$A/README.md" | grep -o '[0-9][0-9]* 项' | head -1 | grep -o '[0-9][0-9]*')
            chknd "c-test 用例数（C README）" "${want:-0}" "${got:-0}"
        else
            printf '  ok   c-test 实跑通过 %s 项\n' "${got:-0}"
        fi
    else
        bad "x86 编译失败"
    fi
    if command -v aarch64-linux-gnu-gcc >/dev/null 2>&1; then
        A64=/tmp/qc-pf-a64.$$
        if sh "$A/build-qcmon.sh" "" "$A64" >/dev/null 2>&1; then
            if command -v qemu-aarch64-static >/dev/null 2>&1; then
                got=$(sh "$A/tests/c-test.sh" "qemu-aarch64-static $A64" 2>/dev/null | sed -n 's/^结果：通过 \([0-9][0-9]*\).*/\1/p')
                [ -n "${got:-}" ] && ok "arm64 实跑通过 $got 项" || bad "arm64 c-test 失败"
            else
                ok "arm64 已构建（无 qemu，未实跑）"
            fi
            rm -f "$A64"
        else
            bad "arm64 编译失败"
        fi
    else
        ok "无交叉编译器，跳过 arm64"
    fi
else
    ok "未加 --full，跳过实跑"
fi

echo
if [ "$FAIL" -eq 0 ]; then
    echo "preflight: 全绿"
    exit 0
else
    echo "preflight: $FAIL 项不合格，别发版"
    exit 1
fi
