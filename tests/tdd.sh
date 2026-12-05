#!/bin/sh
# Quick Charge TDD 入口（C 版）
# 运行期只有 bin/qcmon 一份实现，所以门禁也只剩一层：编译 + 两个 C 测试套件。
set -u
cd "$(dirname "$0")/.." || exit 1

BIN=/tmp/qc-tdd.$$
PASS=0
FAIL=0

say() { printf '\n%s\n' "$*"; }
ok()  { PASS=$((PASS + 1)); printf '  ok   %s\n' "$*"; }
bad() { FAIL=$((FAIL + 1)); printf '  FAIL %s\n' "$*"; }

cleanup() { rm -f "$BIN"; }
trap cleanup EXIT INT TERM

cmd_quick() {
    say "[1/3] 语法"
    for f in action.sh customize.sh post-fs-data.sh service.sh uninstall.sh build-qcmon.sh; do
        if sh -n "$f" 2>/dev/null; then ok "语法 $f"; else bad "语法 $f"; return 1; fi
    done

    say "[2/3] 编译（x86）"
    if sh build-qcmon.sh x86 "$BIN" >/tmp/qc-build.log 2>&1; then
        ok "编译通过"
    else
        bad "编译失败（/tmp/qc-build.log）"; tail -20 /tmp/qc-build.log; return 1
    fi

    say "[3/3] C 测试"
    if sh tests/c-test.sh "$BIN" >/tmp/qc-c-test.log 2>&1; then
        tail -1 /tmp/qc-c-test.log | sed 's/^/  ok   c-test /'
    else
        bad "c-test（/tmp/qc-c-test.log）"; grep -B2 FAIL /tmp/qc-c-test.log | tail -20; return 1
    fi
    if sh tests/cli-test.sh "$BIN" >/tmp/qc-cli.log 2>&1; then
        tail -1 /tmp/qc-cli.log | sed 's/^/  ok   cli  /'
    else
        bad "cli-test（/tmp/qc-cli.log）"; grep -B2 FAIL /tmp/qc-cli.log | tail -20; return 1
    fi
    if sh tests/matrix.sh "$BIN" >/tmp/qc-matrix.log 2>&1; then
        tail -1 /tmp/qc-matrix.log | sed 's/^/  ok   matrix /'
    else
        bad "matrix（/tmp/qc-matrix.log）"; grep FAIL /tmp/qc-matrix.log | tail -10; return 1
    fi
}

cmd_full() {
    local t0 t1
    t0=$(date +%s)
    cmd_quick || return 1
    say "[4/4] 发版预检（arm64 构建 + 跨仓比对）"
    if sh tests/preflight.sh --full >/tmp/qc-preflight.log 2>&1; then
        tail -1 /tmp/qc-preflight.log | sed 's/^/  /'
    else
        grep -E 'FAIL|不合格' /tmp/qc-preflight.log | sed 's/^/  /'; return 1
    fi
    t1=$(date +%s)
    say "全量通过（$((t1 - t0))s）。可以发版。"
}

case "${1:-quick}" in
    quick) cmd_quick ;;
    full)  cmd_full ;;
    *)     echo "用法: sh tests/tdd.sh [quick|full]"; exit 1 ;;
esac

[ "$FAIL" -eq 0 ] || exit 1
