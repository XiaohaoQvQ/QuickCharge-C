#include "qcmon.h"

/* ---------------- 电压红线 ----------------
 * 过压比过热更不可逆：原厂 CV 把单芯压在 4.45~4.50V，真看到 4.575V 说明上限被谁抬开了
 * （票值、阶梯末档、或我们自己）。这里不写 CHG_DISABLE——那是停充，归原厂管——只做一件事：
 * 撤掉本模块的全部干预，让原厂 CV 重新接管，并锁存到拔线为止。
 * 硬线 4610mV 单拍触发（已越过电芯 4.60V 绝对上限），软线按 ovp_mv 连两拍触发。 */
int g_ovp_n = 0;

/* 单芯电压 mV。2S 整包按芯数折算，别把 8.4V 拿去比 4.575V。 */
int ovp_mv(void)
{
    long v = 0;
    if (ps_num("voltage_now", &v) != 0 || v <= 0) return -1;
    v = uv_norm(v) / 1000;
    if (v < 3000) return -1;
    /* 单芯不可能到 6V：>=6000 一定整包。以前写 >6000，双芯恰好报 6000 时
     * 会按单芯比，直接误触红线。 */
    if (v >= 6000) {
        int n = cells_count();
        if (n >= 2) v /= n;
    }
    return (int)v;
}

void ovp_fire(int mv, int hard)
{
    char b[128];
    snprintf(b, sizeof b, "%ld|%d|%s\n", (long)time(NULL), mv, hard ? "hard" : "soft");
    write_str(g_ovp_hold, b);
    g_ovp_n = 0;
    uf_release("电压红线");
    cool_restore();
    /* 电池侧也一起收：boost_hold 每 2 秒仍会把 FCC 写回目标值，
     * 「撤掉全部干预」名不副实。boost_reset 会按 boost.orig 还原节点。 */
    if (f_exists(g_boost_tgt) || f_exists(g_boost_orig)) boost_reset();
    log_msg("W", "charge",
            "电压红线：%dmV 触发（%s），已撤票、还原 cool_down 与 FCC，锁存到拔线",
            mv, hard ? "硬线 4610mV 单拍" : "连两拍");
}

void ovp_tick(void)
{
    int warn;

    if (!g_c.ovp_guard) {
        if (f_exists(g_ovp_hold)) unlink(g_ovp_hold);
        g_ovp_n = 0;
        return;
    }

    /* 拔线才解锁：插着线时 status 会在 Not charging / Full 之间跳，拿它当判据会误放 */
    if (!usb_present()) {
        if (f_exists(g_ovp_hold)) {
            unlink(g_ovp_hold);
            g_ovp_n = 0;
            log_msg("I", "charge", "电压红线：已拔线，锁存解除");
        }
        return;
    }
    if (f_exists(g_ovp_hold)) return;

    int mv = ovp_mv();
    if (mv < 0) return;
    if (mv <= OVP_RELEASE) { g_ovp_n = 0; return; }
    if (mv >= OVP_HARD) { ovp_fire(mv, 1); return; }

    warn = g_c.ovp_mv;
    if (warn < 4300 || warn > 4650) warn = OVP_WARN_DEF;
    if (mv >= warn) {
        if (++g_ovp_n >= 2) ovp_fire(mv, 0);
        return;
    }
    g_ovp_n = 0;
}

void uf_state_write_line(char *out, size_t n)
{
    FILE *f = fopen(g_uf_state_f, "r");
    if (f) {
        char p[16] = "?", b[64];
        int ma = 0;
        if (fgets(b, sizeof b, f)) {
            if (sscanf(b, "%15s %d", p, &ma) >= 1)
                snprintf(out, n, "%s 接管中 %dmA", p, ma);
            else
                snprintf(out, n, "待协议");
        } else snprintf(out, n, "待协议");
        fclose(f);
        return;
    }
    if (!uf_auto_on()) { snprintf(out, n, "已停用（action.sh ufcs on 可恢复）"); return; }
    if (access(g_uf_hold, F_OK) == 0) { snprintf(out, n, "本机节点不可写"); return; }
    snprintf(out, n, "待协议");
}

int app_ufcs(int argc, char **argv)
{
    const char *sub = argc > 2 ? argv[2] : "";
    char b[32];

    if (!*sub) {
        char line[96];
        proto_resolve();
        uf_state_write_line(line, sizeof line);
        printf("节点      %s\n", g_votable);
        printf("协议      %s（%s）\n", g_proto[0] ? g_proto : "?", g_proto_why);
        printf("票值      %s\n", line);
        printf("熔断温度  %d℃%s\n", g_c.ufcs_t, g_c.ufcs_t == 0 ? "（无上限）" : "");
        return 0;
    }
    if (!strcmp(sub, "on")) {
        state_set("ufcs_auto", "1");
        g_c.ufcs_auto = 1;
        unlink(g_uf_hold);
        printf("UFCS/PPS 自动提流：开\n");
        return 0;
    }
    if (!strcmp(sub, "off")) {
        state_set("ufcs_auto", "0");
        g_c.ufcs_auto = 0;
        uf_release("手动停用");
        printf("UFCS/PPS 自动提流：关\n");
        return 0;
    }
    if (!strcmp(sub, "mv")) {
        int v = argc > 3 ? atoi(argv[3]) : 0;
        if (v < 4000 || v > 4600) {
            printf("目标电压需为 4000~4600 的整数\n");
            return 1;
        }
        snprintf(b, sizeof b, "%d", v);
        state_set("ufcs_mv", b);
        g_c.ufcs_mv = v;
        printf("目标电压 -> %dmV\n", v);
        return 0;
    }
    if (!strcmp(sub, "t")) {
        int v = argc > 3 ? atoi(argv[3]) : -1;
        if (v != 0 && (v < 36 || v > 100)) {
            printf("熔断温度需为 0（无上限）或 36~100 的整数\n");
            return 1;
        }
        snprintf(b, sizeof b, "%d", v);
        state_set("ufcs_t", b);
        g_c.ufcs_t = v;
        if (v == 0) printf("提流熔断温度：无上限\n");
        else printf("熔断温度 -> %d℃\n", v);
        return 0;
    }
    printf("用法: ufcs [on|off|mv <4000-4600>|t <0|36-100>]\n");
    return 1;
}

