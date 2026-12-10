#include "qcmon.h"

/* ------------------------------------------------------------------ 电流墙 */

/* 候选表：MTK 5 + 电池侧 9 + oplus 5 + virtual 3 = 22（非 MTK 17）。
 * 以前 16 够用，是因为漏了 bcc 系；补上之后必须扩容，否则静默截尾。 */
#define MAXCURR 24
char g_curr_nodes[MAXCURR][MAXPATH];
int g_curr_n = 0;
int g_curr_ex = -1;      /* 上一次数到的存在个数，-1 = 还没数过 */
char g_curr_plat[16];    /* 建表时的平台判定；other/空 = 这张表可能是早产的 */

void plat_resolve(void)
{
    /* mtk/qcom 认出来就定死；other 多半是启动早期 getprop 还没就绪，不缓存，
     * 试满 8 次还是 other 才认命。与 shell 的 sd_plat_resolve 对齐。 */
    static int tries = 0;
    static time_t t0 = 0;
    if (g_plat[0] && strcmp(g_plat, "other")) return;
    /* 预算按时间窗，不按调用次数：curr_prepare 每 4 轮调一次，8 次大约一分钟
     * 就烧完，启动早期 getprop 还没就绪就直接认命。与 shell 侧统一给 300 秒。 */
    if (!t0) t0 = time(NULL);
    if (time(NULL) - t0 >= 300) return;
    if (tries >= 400) return;
    tries++;
    char b[128] = "";
    FILE *p = popen("getprop ro.soc.manufacturer 2>/dev/null", "r");
    if (p) { if (fgets(b, sizeof b, p)) {} pclose(p); }
    if (strstr(b, "MediaTek") || strstr(b, "MTK")) { snprintf(g_plat, sizeof g_plat, "mtk"); return; }
    if (strstr(b, "Qualcomm")) { snprintf(g_plat, sizeof g_plat, "qcom"); return; }
    b[0] = 0;
    p = popen("getprop ro.board.platform 2>/dev/null", "r");
    if (p) { if (fgets(b, sizeof b, p)) {} pclose(p); }
    if (strstr(b, "mt") || strstr(b, "MT")) snprintf(g_plat, sizeof g_plat, "mtk");
    else if (strstr(b, "sm") || strstr(b, "msm") || strstr(b, "kona") ||
             strstr(b, "taro") || strstr(b, "sun") || strstr(b, "pineapple") ||
             strstr(b, "canoe") || strstr(b, "kalama") || strstr(b, "crow") ||
             strstr(b, "alor"))
        snprintf(g_plat, sizeof g_plat, "qcom");
    else snprintf(g_plat, sizeof g_plat, "other");
}

/* 节点顺序与 _sd_curr_prepare 一致 */
void curr_prepare(void)
{
    plat_resolve();
    /* 平台从 other 认对之后要重算：表只填一次，第一次填在启动早期会漏掉 MTK
     * 那 5 个节点，之后认对也不补 —— 8 次重试等于空转。与 shell 侧一致。 */
    if (g_curr_n && strcmp(g_curr_plat, g_plat) && strcmp(g_plat, "other")) {
        if (!g_curr_plat[0] || !strcmp(g_curr_plat, "other")) {
            g_curr_n = 0;
            /* 重建不留痕的话，日志里和「压根没重建」长得一样。 */
            log_msg("I", "charge", "平台已认对（%s），候选表按新平台重算", g_plat);
        }
    }
    if (g_curr_n) return;
    snprintf(g_curr_plat, sizeof g_curr_plat, "%s", g_plat);

    /* 顺序即优先级，与 shell 的 _sd_curr_prepare 逐条对齐：MTK 输入侧在最前，
     * 其次电池侧（含 bcc 系），最后 oplus_chg 的 class 链接与 virtual 实名。
     * ColorOS 15/16 的 FCC 落在 bcc_max 上，漏了它亮屏快充会直接判「不支持」。 */
    if (!strcmp(g_plat, "mtk")) {
        const char *mtk[] = {
            "battery/input_current_limit",
            "charger/current_max",
            "mtk-master-charger/current_max",
            "mtk-slave-charger/current_max",
            "mtk-battery/current_max",
            NULL
        };
        for (int i = 0; mtk[i] && g_curr_n < MAXCURR; i++)
            snprintf(g_curr_nodes[g_curr_n++], MAXPATH, "%s/%s", g_ps, mtk[i]);
    }
    const char *base[] = {
        "battery/constant_charge_current_max",
        "battery/constant_charge_current",
        "battery/bcc_current",
        "battery/bcc_max",
        "battery/charge_control_limit",
        "battery/current_max",
        "main/constant_charge_current_max",
        "bms/current_max",
        "usb/current_max",
        NULL
    };
    for (int i = 0; base[i] && g_curr_n < MAXCURR; i++)
        snprintf(g_curr_nodes[g_curr_n++], MAXPATH, "%s/%s", g_ps, base[i]);
    {
        const char *op[] = { "bcc_current", "bcc_max", "normal_current_now",
                             "chg_current_max", "current_max", NULL };
        char p[MAXPATH + 32];
        for (int i = 0; op[i] && g_curr_n < MAXCURR; i++) {
            snprintf(p, sizeof p, "%s/%s", g_oplus, op[i]);
            snprintf(g_curr_nodes[g_curr_n++], MAXPATH, "%s", p);
        }
        const char *vir[] = {
            "/sys/devices/virtual/oplus_chg/battery/bcc_current",
            "/sys/devices/virtual/oplus_chg/battery/chg_current_max",
            "/sys/devices/virtual/oplus_chg/battery/current_max",
            NULL
        };
        for (int i = 0; vir[i] && g_curr_n < MAXCURR; i++)
            snprintf(g_curr_nodes[g_curr_n++], MAXPATH, "%s", vir[i]);
    }
}

/* 候选里真正存在的有几个。启动早期 sysfs 没就绪时是 0，但下一次调用会重新数
 * —— 不存在「缓存空结果」这回事，缓存的是候选路径本身。 */
int curr_existing(void)
{
    int n = 0;
    for (int i = 0; i < g_curr_n; i++)
        if (access(g_curr_nodes[i], F_OK) == 0) n++;
    return n;
}

/* ------------------------------------------------------------------ 亮屏快充 */

int scr_node(char *out, size_t n)
{
    const char *rel[] = {
        "/sys/module/oplus_chg/parameters/ignore_screen_state",
        "/sys/module/oplus_chg_v2/parameters/ignore_screen_state",
        "/sys/module/oplus_charge/parameters/ignore_screen_state",
        "/sys/module/oplus_chg/parameters/chg_ignore_screen_state",
        NULL
    };
    for (int i = 0; rel[i]; i++) {
        char p[MAXPATH];
        if (access(rp(rel[i], p, sizeof p), F_OK) == 0) { snprintf(out, n, "%s", p); return 0; }
    }
    return -1;
}

/* 输入侧节点：写它等于改 USB 端口/协议能力，会打断 PD/VOOC 协商。
 * 与 shell 的 sd_scr_is_input 对齐；宁可判「本机不支持」也不碰。 */
int scr_is_input(const char *p)
{
    return strstr(p, "/usb/") || strstr(p, "/charger/") ||
           strstr(p, "/pc_port/") || strstr(p, "/wireless/") ||
           strstr(p, "input_current_limit");
}

/* 优先级：电池侧 FCC → 电池侧 current_max → 欧加 chg_current_max。
 * chg_current_max 才是欧加真正的充电电流上限；漏掉它会一路落到 usb/current_max
 * （充电器能力值，常见固定 2A），把 2A 当目标反而压功率。
 * 3.0.3 及更早把 usb/current_max 当兜底，实测 OPPO Find X8 60W→37W、
 * 一加 12 停 33W，3.0.4 在 shell 侧删掉了这个候选；C 版这里必须一致。 */
int scr_fcc_node(char *out, size_t n)
{
    curr_prepare();
    /* bcc_current 在欧加上是双电芯分电流上限（可写）；bcc_parms 第 9 段才是实测值。
     * normal_current_now 按名字是「当前普通充电电流」，更像读数，沉到最后只作兜底。 */
    const char *pref[] = { "constant_charge_current_max", "bcc_current", "bcc_max",
                           "battery/current_max", "chg_current_max",
                           "normal_current_now", NULL };
    for (int p = 0; pref[p]; p++) {
        for (int i = 0; i < g_curr_n; i++) {
            if (!strstr(g_curr_nodes[i], pref[p])) continue;
            if (scr_is_input(g_curr_nodes[i])) continue;
            if (access(g_curr_nodes[i], F_OK) == 0) { snprintf(out, n, "%s", g_curr_nodes[i]); return 0; }
        }
    }
    for (int i = 0; i < g_curr_n; i++) {
        const char *q = g_curr_nodes[i];
        if (scr_is_input(q)) continue;
        size_t l = strlen(q);
        /* 长度要按整段后缀算："/current_max" 是 12 字节，"/constant_charge_current" 是 24，
         * 之前写成 11/21，strcmp 永远不等，这条兜底其实一直没生效过。 */
        if ((l > 12 && !strcmp(q + l - 12, "/current_max")) ||
            (l > 24 && !strcmp(q + l - 24, "/constant_charge_current"))) {
            if (access(q, F_OK) == 0) { snprintf(out, n, "%s", q); return 0; }
        }
    }
    return -1;
}

int scr_read_ma(const char *path, int *ma)
{
    int v;
    if (read_int(path, &v) < 0) return -1;
    if (v < 0) return -1;
    *ma = v > 100000 ? v / 1000 : v;
    return 0;
}

/* 记下息屏时的正常 FCC，作为亮屏接管的目标 */
void scr_learn(void)
{
    char fcc[MAXPATH];
    int v = 0;
    if (scr_fcc_node(fcc, sizeof fcc) < 0) return;
    if (scr_read_ma(fcc, &v) < 0) return;
    /* 与 shell 的 sd_scr_learn 2500 对齐：低于 2.5A 多半是驱动已经压过流，
     * 学成基准会让亮屏接管一路按低值写，越提越低。 */
    if (v < 2500) return;
    if (v > 12000) v = 12000;

    int old = 0;
    char b[32];
    if (read_line(g_fcc_norm, b, sizeof b) == 0) old = atoi(b);
    if (v > old) {
        snprintf(b, sizeof b, "%d\n", v);
        write_str(g_fcc_norm, b);
    }
}

/* 0=有目标 2=还没基准 */
int scr_target(int *tgt)
{
    char b[32];
    if (read_line(g_fcc_norm, b, sizeof b) < 0) return 2;
    int n = atoi(b);
    if (n <= 0) return 2;
    if (n > 12000) n = 12000;
    /* 不看电池温度：亮屏就按息屏学到的峰值顶回去 */
    *tgt = n;
    return *tgt >= 500 ? 0 : 2;
}

void scr_release(void)
{
    /* 退出（拔线/关模式）时按原值还原。
     * 电流类节点先看现状：驱动已经放宽（息屏边界/温控回收）就别拿旧值压回去，
     * 与 shell 的 sd_scr_release 一致；开关型参数（ignore_screen_state 的 0/1）照常还原。 */
    FILE *f = fopen(g_scr_orig, "r");
    if (f) {
        char line[400];
        while (fgets(line, sizeof line, f)) {
            char *bar = strchr(line, '|');
            if (!bar) continue;
            *bar = 0;
            char *val = bar + 1;
            char *e = val + strlen(val);
            while (e > val && (e[-1] == '\n' || e[-1] == '\r')) *--e = 0;
            if (!line[0] || !val[0]) continue;
            if (access(line, F_OK) != 0) continue;
            int orig = atoi(val);
            if (orig >= 100) {              /* 电流量级才做放宽判断 */
                int now = 0;
                if (read_int(line, &now) == 0 && now > orig) continue;
            }
            write_str(line, val);
        }
        fclose(f);
        unlink(g_scr_orig);
    }
    g_scr_on = 0;
    g_scr_way_s[0] = 0;
    unlink(g_scr_way);
}

int scr_active(void) { return g_scr_on || access(g_scr_orig, F_OK) == 0; }

void scr_save_orig(const char *path, const char *raw)
{
    if (access(g_scr_orig, F_OK) == 0) return;
    char line[400];
    int n = snprintf(line, sizeof line, "%s|%s\n", path, raw);
    write_str(g_scr_orig, line);
    (void)n;
}

/* 0 成功；2 没基准；3 偏热；1 不支持 */
int scr_apply(void)
{
    char node[MAXPATH];
    if (scr_node(node, sizeof node) == 0) {
        if (access(g_scr_orig, F_OK) != 0) {
            char raw[32] = "";
            read_line(node, raw, sizeof raw);
            if (raw[0]) scr_save_orig(node, raw);
        }
        if (write_str(node, "1\n") < 0) return 1;
        int v = 0;
        if (read_int(node, &v) < 0) return 1;
        if (v != 1) return 1;
        g_scr_on = 1;
        snprintf(g_scr_way_s, sizeof g_scr_way_s, "kernel");
        write_str(g_scr_way, "kernel\n");
        unlink(g_scr_fail);
        return 0;
    }

    char fcc[MAXPATH];
    if (scr_fcc_node(fcc, sizeof fcc) < 0) return 1;
    /* 息屏也走同一条写回逻辑：驱动在息屏边界会重算 FCC，热管理也可能顺手压下来 */

    int tgt = 0;
    int rc = scr_target(&tgt);
    if (rc == 3) return 3;
    if (rc != 0) return 2;

    int cur = 0;
    if (scr_read_ma(fcc, &cur) < 0) return 1;
    /* 单位看节点原始量级，别看归一后的 cur：cur 已经是 mA，拿它判永远不成立，
     * 对 µA 节点就会写进 3000（=3mA），接管等于没接管。 */
    char raw[32] = "";
    read_line(fcc, raw, sizeof raw);
    int ua = atoi(raw) > 100000;
    g_scr_cur = cur;
    {
        const char *base = strrchr(fcc, '/');
        snprintf(g_scr_node, sizeof g_scr_node, "%s", base ? base + 1 : fcc);
    }
    if (cur >= tgt) {
        g_scr_on = 1;
        snprintf(g_scr_way_s, sizeof g_scr_way_s, "fcc");
        write_str(g_scr_way, "fcc\n");
        unlink(g_scr_fail);
        return 0;
    }
    /* 死区：离目标不到 25% 不写。驱动自己也在按温度和电压动态算 FCC，
     * 贴着目标值来回覆盖，电流就在两档之间反复跳，曲线成锯齿。 */
    if (cur >= tgt * 3 / 4) {
        g_scr_on = 1;
        snprintf(g_scr_way_s, sizeof g_scr_way_s, "fcc");
        write_str(g_scr_way, "fcc\n");
        unlink(g_scr_fail);
        return 0;
    }

    if (access(g_scr_orig, F_OK) != 0) {
        /* 复用上面为判断单位读过的同一份原文，不再重读节点 */
        if (!raw[0]) snprintf(raw, sizeof raw, "%d", cur);
        scr_save_orig(fcc, raw);
    }
    char b[32];
    snprintf(b, sizeof b, "%d\n", ua ? tgt * 1000 : tgt);
    if (write_str(fcc, b) < 0) return 1;

    int back = 0;
    if (scr_read_ma(fcc, &back) < 0) return 1;
    if (back < tgt * 8 / 10) return 1;
    g_scr_on = 1;
    snprintf(g_scr_way_s, sizeof g_scr_way_s, "fcc");
    write_str(g_scr_way, "fcc\n");
    unlink(g_scr_fail);
    return 0;
}

long g_scr_fail_at = 0;      /* 上一次记「本机不支持」的时刻 */

void scr_tick(void)
{
    static char logged[16] = "";

    if (!strcmp(g_c.temp_mode, "off")) {
        if (scr_active()) {
            scr_release();
            logged[0] = 0;
            log_msg("I", "charge", "亮屏快充：已退出，屏幕状态恢复");
        }
        return;
    }

    /* 电压红线锁存期间不碰 FCC：这时候要的是「撤掉全部干预」，
     * 否则亮屏快充每一拍都会把刚还原的节点重新顶回去（boost 那边同理）。 */
    if (f_exists(g_ovp_hold)) {
        if (scr_active()) scr_release();
        logged[0] = 0;
        return;
    }

    char st[32];
    batt_status(st, sizeof st);
    if (!strcmp(st, "Full")) {
        /* 满电时系统自己就在收电流，接管/解除都没意义；也不能算「本机不支持」，
         * 否则插着线满电放一夜，日志被这条 W 淹掉。 */
        if (scr_active()) { scr_release(); logged[0] = 0; }
        return;
    }
    if (strcmp(st, "Charging")) {
        if (scr_active()) { scr_release(); logged[0] = 0; }
        return;
    }

    /* 助推接管 FCC 时让位：两个都写同一个节点会互相踩，而助推的目标比「回息屏峰值」更高。
     * 放在屏幕判断之前：助推不区分亮息屏，息屏充电同样要提流。 */
    if (boost_on() && access(g_boost_tgt, F_OK) == 0) {
        /* 只清自己的状态，不调 scr_release：那会把旧原值写回去，正好盖掉 boost 刚写的值 */
        g_scr_on = 0;
        g_scr_way_s[0] = 0;
        unlink(g_scr_way);
        logged[0] = 0;
        return;
    }

    if (!g_screen_on) {
        /* 息屏只学基准，不写任何节点：驱动在息屏边界会自己把 FCC 放到协议峰值，
         * 模块这时候回写等于替驱动踩刹车（2.9.73~3.0.4 的老 bug，实测 60W 掉 30W）。
         * 内核参数那条一写就是「永久忽略屏幕」，息屏必须还原给驱动。 */
        scr_learn();
        char node[MAXPATH];
        if (scr_node(node, sizeof node) == 0 && scr_active()) { scr_release(); logged[0] = 0; }
        return;
    }

    /* 不设温度闸：亮屏就接管，直到没在充电为止 */

    switch (scr_apply()) {
        case 0: {
            g_scr_fail_at = 0;      /* 这次成功，下次失败要立刻记 */
            if (strcmp(g_scr_way_s, logged)) {
                if (!strcmp(g_scr_way_s, "kernel"))
                    log_msg("I", "charge", "亮屏快充：已接管（内核 ignore_screen_state）");
                else {
                    char b[32] = "";
                    read_line(g_fcc_norm, b, sizeof b);
                    log_msg("I", "charge",
                            "亮屏快充：已接管（回写 FCC，目标 %smA，节点 %s 实读 %dmA）",
                            b[0] ? b : "?", g_scr_node[0] ? g_scr_node : "?", g_scr_cur);
                }
                snprintf(logged, sizeof logged, "%s", g_scr_way_s);
            }
            break;
        }
        case 2:
            if (g_screen_on && strcmp(logged, "wait")) {
                log_msg("I", "charge", "亮屏快充：还没有基准值，先息屏充一次再亮屏");
                snprintf(logged, sizeof logged, "wait");
            }
            break;
        default:
            /* 息屏时失败不落「本机不支持」：节点偶尔读不到，落盘后要等重启才恢复 */
            if (scr_active()) scr_release();
            if (g_screen_on) {
                /* 状态变了记一条；一直不支持就每 30 分钟兜底一条 ——
                 * 按轮记会把日志占满（实测 78 条），只记一次又会让后来的人
                 * 以为这事早就过去了。 */
                long now = (long)time(NULL);
                if (strcmp(logged, "fail") || now - g_scr_fail_at >= 1800) {
                    log_msg("W", "charge", "亮屏快充：本机不支持（无屏幕状态参数，FCC 也写不进去）");
                    snprintf(logged, sizeof logged, "fail");
                    g_scr_fail_at = now;
                }
                write_str(g_scr_fail, "1\n");
            }
            break;
    }
}

/* ---------------------------------------------------------------- 功率助推 */
/*
 * 电池侧 FCC 是驱动按温度/电压/SOC 算出来的结果：真实电芯一热，它就自己往下收，
 * 而模块以前只在亮屏时把 FCC 顶回「息屏学到的峰值」——等于承认了驱动给的上限。
 * boost 换一个思路：在当前值上主动加一档，20 秒后看电池侧实际功率涨没涨；
 * 涨了继续加，没涨就退回上一档并锁定这次充电。
 *
 * 为什么用相对爬坡而不是查表给绝对值：同一台机器在 12V 固定档（36W 上限）和
 * PPS 档（45W+ 上限）的余量完全不同，写死一个数总有一边会掉压重协商。
 * 让功率自己说话，就不会超出充电器能力。
 */

int boost_on(void) { return g_c.boost == 1; }

void boost_reset(void)
{
    unlink(g_boost_tgt);
    unlink(g_boost_best);
    unlink(g_boost_pwr);
    unlink(g_boost_lock);
    unlink(g_boost_try);
    g_boost_at = 0;
    /* 还原节点：拔线时驱动本来就会重算，这里只是别把我们的值留在 sysfs 里 */
    FILE *f = fopen(g_boost_orig, "r");
    if (f) {
        char line[400];
        while (fgets(line, sizeof line, f)) {
            char *bar = strchr(line, '|');
            if (!bar) continue;
            *bar = 0;
            char *val = bar + 1;
            char *e = val + strlen(val);
            while (e > val && (e[-1] == '\n' || e[-1] == '\r')) *--e = 0;
            if (!line[0] || !val[0]) continue;
            if (access(line, F_OK) != 0) continue;
            write_str(line, val);
        }
        fclose(f);
        unlink(g_boost_orig);
    }
}

/* 电池侧功率，单位 0.1W。拿不到返回 -1，调用方跳过这一轮——
 * 不能当 0 比，0 会被「功率掉了」误判成回退。 */
static int boost_pwr_w(long *out)
{
    long v = 0;
    if (ps_num("voltage_now", &v) != 0 || v <= 0) return -1;
    v = uv_norm(v) / 1000;                 /* mV */
    if (v < 2500) return -1;
    long i = chg_current();                /* µA，带符号 */
    if (i < 0) i = -i;
    if (i < 100000) return -1;
    /* 双电芯：电压报单芯、电流报串联，乘积只有实际一半（同 cool_pwr_w） */
    long n = 1;
    if (v < 6000) {
        int c = cells_count();
        if (c >= 2) n = c;
    }
    /* mA × mV = µW；/100000 得 0.1W。先除再乘，避免 4.2e3 × 8e6 溢出 32 位。 */
    *out = (i / 1000) * v / 100000 * n;
    return 0;
}

static void boost_mark_locked(const char *why)
{
    write_str(g_boost_lock, "1\n");
    log_msg("I", "charge", "功率助推：%s", why);
}

void boost_tick(void)
{
    if (!boost_on()) {
        if (f_exists(g_boost_tgt)) boost_reset();
        return;
    }
    /* 温度模式关掉 = 用户不想让模块干预充电，boost 也一起停 */
    if (!strcmp(g_c.temp_mode, "off")) {
        if (f_exists(g_boost_tgt)) boost_reset();
        return;
    }
    char st[32];
    batt_status(st, sizeof st);
    if (strcmp(st, "Charging")) { boost_reset(); return; }

    /* 电压红线锁存期间不插手：这时候要最少干预 */
    if (f_exists(g_ovp_hold)) return;

    long now = (long)time(NULL);
    if (now - g_boost_at < 20) return;
    g_boost_at = now;

    if (f_exists(g_boost_lock)) return;    /* 本轮已锁定，只保持 */

    char fcc[MAXPATH];
    if (scr_fcc_node(fcc, sizeof fcc) < 0) return;
    int cur = 0;
    if (scr_read_ma(fcc, &cur) < 0) return;
    /* 门槛按「预充/涓流」定，不按「快充起步」定：12V 固定档的 FCC 本来就只有
     * 2400mA 左右，用 2500 当门槛会把最该提的那一档直接排除。 */
    if (cur < 800) return;

    long pwr = 0;
    if (boost_pwr_w(&pwr) < 0) return;

    /* 手动指定目标：跳过爬坡，直接压住 */
    if (g_c.boost_ma > 0) {
        int tgt = g_c.boost_ma;
        if (tgt > 12000) tgt = 12000;
        char b[32] = "";
        read_line(g_boost_tgt, b, sizeof b);
        if (atoi(b) != tgt) {
            char o[32];
            snprintf(o, sizeof o, "%d\n", tgt);
            write_str(g_boost_tgt, o);
            log_msg("I", "charge", "功率助推：按设定压 %dmA（当前 %dmA，%ld.%ldW）",
                    tgt, cur, pwr / 10, pwr % 10);
        }
        return;
    }

    char b[32] = "";
    if (read_line(g_boost_tgt, b, sizeof b) < 0) {
        /* 首档：+30%。这一档只是探路，不指望一步到位 */
        int tgt = cur * 13 / 10;
        if (tgt > 12000) tgt = 12000;
        if (tgt <= cur) return;
        char o[32];
        snprintf(o, sizeof o, "%d\n", cur);  write_str(g_boost_best, o);
        snprintf(o, sizeof o, "%ld\n", pwr); write_str(g_boost_pwr, o);
        snprintf(o, sizeof o, "%d\n", tgt);  write_str(g_boost_tgt, o);
        log_msg("I", "charge", "功率助推：起步 %dmA → %dmA（当前 %ld.%ldW）",
                cur, tgt, pwr / 10, pwr % 10);
        return;
    }

    int tgt = atoi(b);
    if (tgt <= 0) return;
    long prev = 0;
    b[0] = 0;
    read_line(g_boost_pwr, b, sizeof b);
    prev = atol(b);

    /* 涨 2W 以上才算这一档有效：1W 在采样噪声里 */
    if (pwr >= prev + 20) {
        char o[32];
        snprintf(o, sizeof o, "%d\n", tgt);  write_str(g_boost_best, o);
        snprintf(o, sizeof o, "%ld\n", pwr); write_str(g_boost_pwr, o);
        int nt = tgt * 112 / 100;
        if (nt > 12000) nt = 12000;
        snprintf(o, sizeof o, "%d\n", nt);   write_str(g_boost_tgt, o);
        log_msg("I", "charge", "功率助推：%ld.%ldW → %ld.%ldW，目标提到 %dmA",
                prev / 10, prev % 10, pwr / 10, pwr % 10, nt);
    } else {
        int best = cur;
        b[0] = 0;
        if (read_line(g_boost_best, b, sizeof b) == 0 && atoi(b) > 0) best = atoi(b);
        char o[32];
        snprintf(o, sizeof o, "%d\n", best);
        write_str(g_boost_tgt, o);
        snprintf(o, sizeof o, "功率助推：%dmA 没换来功率（%ld.%ldW → %ld.%ldW），回退 %dmA 并锁定",
                 tgt, prev / 10, prev % 10, pwr / 10, pwr % 10, best);
        boost_mark_locked(o);
    }
}

/* 保持：切片里每 2 秒补写一次。驱动按自己节拍重算 FCC，我们只比它快一点；
 * 读回已经达到目标就不写，避免无意义的 sysfs 写。 */
void boost_hold(void)
{
    /* 电压红线锁存期间不再写 FCC：这时候要的是「撤掉全部干预」，
     * 否则 tick 停了、hold 还在每 2 秒把节点压回去。 */
    if (f_exists(g_ovp_hold)) return;
    if (!f_exists(g_boost_tgt)) return;
    if (!boost_on()) return;

    char b[32] = "";
    if (read_line(g_boost_tgt, b, sizeof b) < 0) return;
    int tgt = atoi(b);
    if (tgt < 800) return;

    char fcc[MAXPATH];
    if (scr_fcc_node(fcc, sizeof fcc) < 0) return;
    int cur = 0;
    if (scr_read_ma(fcc, &cur) < 0) return;
    if (cur >= tgt) return;

    char raw[32] = "";
    read_line(fcc, raw, sizeof raw);
    if (access(g_boost_orig, F_OK) != 0) {
        char line[400];
        snprintf(line, sizeof line, "%s|%s\n", fcc, raw[0] ? raw : "0");
        write_str(g_boost_orig, line);
    }
    int ua = atoi(raw) > 100000;
    char w[32];
    snprintf(w, sizeof w, "%d\n", ua ? tgt * 1000 : tgt);
    int wr = write_str(fcc, w);
    if (wr == 0) {
        /* 内核可能按 bcc_max 截断：目标 3120、上限 3000 时读回 3000。
         * 差距在 10% 内按截断处理，把目标收到实际值——否则每 2 秒白写一次。
         * 掉回原值（差距大）是驱动重算，继续压，这才是 boost 要对抗的。 */
        int back = 0;
        if (scr_read_ma(fcc, &back) == 0 && back > 0 && back < tgt && back >= tgt * 9 / 10) {
            char b2[32];
            snprintf(b2, sizeof b2, "%d\n", back);
            write_str(g_boost_tgt, b2);
            log_msg("D", "charge", "功率助推：节点上限 %dmA，目标收到该值", back);
        }
    }
    if (wr < 0) {
        /* 当前节点写不进：记一次，删目标让下一轮换下一个候选，别每 2 秒重试同一处 */
        char tb[32] = "";
        int n = 0;
        if (read_line(g_boost_try, tb, sizeof tb) == 0) n = atoi(tb);
        n++;
        snprintf(tb, sizeof tb, "%d\n", n);
        write_str(g_boost_try, tb);
        unlink(g_boost_tgt);
        const char *bn = strrchr(fcc, '/');
        if (n >= 3) {
            /* 连续三个候选都写不进，本机就没有可写的电池侧电流节点了 */
            write_str(g_boost_lock, "1\n");
            log_msg("W", "charge", "功率助推：候选电流节点都写不进去，已停止（本机只读）");
        } else {
            log_msg("D", "charge", "功率助推：%s 写不进去，换下一个候选",
                    bn ? bn + 1 : fcc);
        }
    }
}

/* -------------------------------------------------------------- cool_down */
/*
 * cool_down 是 OPlus 的亮屏降流标记：灭屏 0，亮屏 3~13，与温度无关
 * （实测电池 33.8℃ 照样跳到 7）。它是「结果」，不是开关。
 *
 * 3.0~3.1.12 这里往它写过 0（"降流解除"），三次实测全是净损失：
 *   PKB110 写 2→0：18W → 9.7W，一路抖到 6W
 *   PKX110 写 0→1：32W → 9W，tech 7→14
 *   PJD110 写 3→0：33.6W → 2.2W，随后 45 分钟没回到 10W 以上
 *     （同一秒 vusb 8V→5.15V、imax 2.00A→0.50A、vooc 1→0、type→Unknown，
 *      也就是写入这个动作让驱动重选档、重走协议协商，只能拔插线恢复）。
 * 对照组在同一分钟里：驱动自己把 cool_down 清到 0 时功率 31.5W 正常 ——
 * 同一个值、同一台机器，差别只在"谁写的"。所以这里只读不写。
 */

char g_cool_path[MAXPATH];
int g_cool_none = 0;
int g_cool_logged = -99;      /* 上一次记下的档位，-99 = 还没记过 */

int cool_node(char *out, size_t n)
{
    if (g_cool_none) return -1;
    if (g_cool_path[0] && access(g_cool_path, F_OK) == 0) {
        snprintf(out, n, "%s", g_cool_path);
        return 0;
    }
    static const char *cand[] = {
        "/sys/class/oplus_chg/battery/cool_down",
        "/sys/class/oplus_chg/battery/oplus_cool_down",
        "/sys/class/oplus_chg/charger/cool_down",
        NULL
    };
    for (int i = 0; cand[i]; i++) {
        char p[MAXPATH + 96];
        snprintf(p, sizeof p, "%s%s", g_sys, cand[i]);
        if (access(p, F_OK) == 0) {
            snprintf(g_cool_path, sizeof g_cool_path, "%s", p);
            snprintf(out, n, "%s", p);
            return 0;
        }
    }
    g_cool_none = 1;
    return -1;
}

/* 电池侧功率（W）。读不到返回 -1，调用方按 0 处理。 */
long cool_pwr_w(void)
{
    long v = 0;
    if (ps_num("voltage_now", &v) != 0 || v <= 0) return -1;
    long i = chg_current();
    if (i == 0) return -1;
    if (i < 0) i = -i;
    v = uv_norm(v);
    /* 双电芯机型的 voltage_now 报单芯、current_now 报串联电流，直接相乘只有实际一半。
     * 电压已是整包口径（≥6V）就不再乘，避免重复。 */
    long n = 1;
    if (v < 6000000) {
        int c = cells_count();
        if (c >= 2) n = c;
    }
    return i * v / 1000000000000LL * n;
}

/* 把写下去的 0 还原成原值；没有备份就什么都不做。 */
void cool_restore(void)
{
    if (!f_exists(g_cool_orig)) return;
    char line[400] = "";
    if (read_line(g_cool_orig, line, sizeof line) == 0) {
        char *b1 = strchr(line, '|');
        if (b1) {
            *b1 = 0;
            char *val = b1 + 1;
            char *b2 = strchr(val, '|');
            if (b2) *b2 = 0;
            /* 只还原我们自己写进去的 0：驱动/系统已经把档位改成别的值，就别再压回去
             * （卸载脚本一直有这个判断，守护这边漏了，跨开机残留时会写回过期档位） */
            int cur = -1;
            if (line[0] && val[0] && access(line, F_OK) == 0 &&
                read_int(line, &cur) == 0 && cur == 0) {
                char v[32];
                snprintf(v, sizeof v, "%s\n", val);
                write_str(line, v);
            }
        }
    }
    unlink(g_cool_orig);
    g_cool_logged = 999;   /* 强制下一次重新记录 */
}

/* cool_down 是「结果」不是开关：驱动只在屏幕状态变化时重算，被压在 2 档后不会
 * 自己回 0，亮屏充电就停在 6~9W。3.0.x 无条件写 0，多数机器立刻满速；3.1.13 实测
 * 到反例（PKB110 18W→9.7W、PJD110 33.6W→2.2W，只能拔插线恢复）改成只读，代价是
 * 这类机器一直卡在 7W。这里只在确实被降流时写，写完 20 秒复查功率，反噬就回退并
 * 本次开机拉黑；原值落盘，cool off 与卸载都会还原。 */
void cool_tick(void)
{
    char node[MAXPATH];

    /* 电压红线锁存期间不碰 cool_down：此时要最少干预，再写一次可能把上限重新抬开 */
    if (f_exists(g_ovp_hold)) return;

    if (cool_node(node, sizeof node) < 0) {
        if (g_cool_logged != -1) {
            log_msg("W", "charge", "cool_down：本机没有这个节点，跳过");
            g_cool_logged = -1;
        }
        return;
    }

    char st[32];
    batt_status(st, sizeof st);
    if (strcmp(st, "Charging") && strcmp(st, "Full")) return;

    int cur = 0;
    if (read_int(node, &cur) < 0) {
        /* 节点在、读不到：以前是静默 return，日志里看不出「根本没在管」 */
        if (g_cool_logged != -2) {
            log_msg("W", "charge", "cool_down 节点存在但读不到（%s），降流状态未知", node);
            g_cool_logged = -2;
        }
        return;
    }

    int on = g_c.cool_unlock;
    /* cool.bad 内容：`uptime|连续失败次数`。只在同一次开机内有效（重启后 uptime 归零
     * 即作废），且连续失败 3 次才真正拉黑：实测系统会反复把 cool_down 写回 3/6，
     * 一次复查没起来就整机放弃，等于把本来能用的解锁废掉。 */
    int bad = 0;
    int bad_n = 0;
    if (f_exists(g_cool_bad)) {
        char bl[64] = "";
        long bat = 0;
        if (read_line(g_cool_bad, bl, sizeof bl) == 0) {
            char *sep = strchr(bl, '|');
            bat = strtol(bl, NULL, 10);
            if (sep) bad_n = (int)strtol(sep + 1, NULL, 10);
            if (bad_n < 0) bad_n = 0;
        }
        long nowb = up_ticks();
        if (nowb < bat) {
            unlink(g_cool_bad);           /* 重启过，作废 */
            bad_n = 0;
        } else if (bad_n >= 3) {
            bad = 1;
        }
    }

    /* 复查上一轮写入：20 秒后功率没起来（或更差）就回退。
     * 关键是分清两种失败：
     *   1) cool_down 又被系统写成非 0（重压）→ 不是我们写坏了，冷却后重试，不计失败；
     *   2) cool_down 仍是我们写的 0、功率却没起来 → 本机这个节点确实没用，计一次失败。
     * 连续 3 次第 2 种才拉黑本次开机。 */
    if (f_exists(g_cool_orig) && !bad) {
        char line[400] = "", *p = NULL, *o = NULL, *at = NULL, *pv = NULL;
        long prevp = 0;
        if (read_line(g_cool_orig, line, sizeof line) == 0) {
            p = line;
            char *b1 = strchr(p, '|');
            if (b1) {
                *b1 = 0;
                o = b1 + 1;
                char *b2 = strchr(o, '|');
                if (b2) {
                    *b2 = 0;
                    at = b2 + 1;
                    char *b3 = strchr(at, '|');
                    if (b3) { *b3 = 0; pv = b3 + 1; }
                }
            }
        }
        long atn = at ? strtol(at, NULL, 10) : 0;
        if (pv) prevp = strtol(pv, NULL, 10);
        long now = up_ticks();

        if (now < atn) {
            /* 重启过，uptime 归零：这次写入的结果已经无从判断。
             * 只丢弃备份、不写回——重启后驱动多半已把档位重置，
             * 这时读到的 0 更可能是系统自己设的，把旧档位压回去等于替系统做决定。 */
            char keep[16] = "?";
            if (o) snprintf(keep, sizeof keep, "%s", o);
            unlink(g_cool_orig);
            g_cool_logged = 999;
            log_msg("I", "charge", "降流解锁：丢弃上次开机的 cool_down 备份（原值 %s 不写回）", keep);
            return;
        } else if (now - atn >= 20) {
            long pwr = cool_pwr_w();
            if (pwr < 0) pwr = 0;
            if (pwr < prevp + 2) {
                /* 读当前档位：非 0 说明系统已重新压制，我们的 0 被覆盖，不是节点无效 */
                char rb[24] = "";
                long cur2 = 0;
                int cur_ok = 0;
                if (read_line(node, rb, sizeof rb) == 0) {
                    char *e = NULL;
                    cur2 = strtol(rb, &e, 10);
                    if (e != rb && cur2 >= 0) cur_ok = 1;
                }
                if (cur_ok && cur2 != 0) {
                    char b[32];
                    snprintf(b, sizeof b, "%ld|60\n", now);
                    write_str(g_cool_wait, b);
                    unlink(g_cool_orig);
                    log_msg("I", "charge",
                            "降流解锁：系统把档位重压回 %ld（%ldW→%ldW），冷却 60 秒再试",
                            cur2, prevp, pwr);
                    return;
                }
                char keep[16] = "?";
                if (o) snprintf(keep, sizeof keep, "%s", o);
                bad_n++;
                cool_restore();
                {
                    char b[48];
                    snprintf(b, sizeof b, "%ld|%d\n", now, bad_n);
                    write_str(g_cool_bad, b);
                }
                if (bad_n >= 3) {
                    bad = 1;
                    log_msg("W", "charge",
                            "降流解锁：写入后功率没起来（%ldW→%ldW，连续 %d 次），已还原 cool_down=%s，本次开机不再尝试",
                            prevp, pwr, bad_n, keep);
                } else {
                    char b[32];
                    snprintf(b, sizeof b, "%ld|120\n", now);
                    write_str(g_cool_wait, b);
                    log_msg("W", "charge",
                            "降流解锁：写入后功率没起来（%ldW→%ldW，第 %d/3 次），已还原 cool_down=%s，2 分钟后再试",
                            prevp, pwr, bad_n, keep);
                }
                return;
            }
            unlink(g_cool_orig);
            unlink(g_cool_bad);
            bad_n = 0;
            log_msg("I", "charge", "降流解锁生效：%ldW→%ldW", prevp, pwr);
        }
    }

    if (cur == g_cool_logged) return;
    if (cur > 0) {
        int bt = batt_temp_ps();
        long ia = chg_current();
        if (ia < 0) ia = -ia;
        /* cool_down>0 但电流已经 >2.5A：本机这个节点不是「限流档位」。
         * 一加 13T（OPD2413）实测 cool=10 对应 43W、cool=0 对应 18W，负相关。
         * 此时说「亮屏降流档位」会把排查带偏，也不再按档位去写 0。 */
        if (ia >= 2500000)
            log_msg("I", "charge",
                    "cool_down=%d（电池 %d℃ 电流 %ldmA，未见限流；本机该节点语义与预期不同）",
                    cur, bt >= 0 ? bt : -1, ia / 1000);
        else
            log_msg("I", "charge", "cool_down=%d（亮屏降流档位，电池 %d℃ 壳温 %s）",
                    cur, bt >= 0 ? bt : -1, g_tl_out[0] ? g_tl_out : "-");
    } else {
        log_msg("I", "charge", "cool_down=0（当前没被降流）");
    }
    g_cool_logged = cur;

    if (cur == 0 || !on || bad) return;
    if (f_exists(g_cool_orig)) return;

    /* 电池真到 45℃ 以上就不动它：降流是对的，替它解降流只会更热 */
    int bt = batt_temp_ps();
    if (bt < 0) bt = 0;
    if (bt >= 45) return;

    /* 只在确实被降流时写：电流已经 2.5A 以上说明没被压，写它反而触发重选档 */
    long iab = chg_current();
    if (iab < 0) iab = -iab;
    if (iab >= 2500000) return;

    long pwr = cool_pwr_w();
    if (pwr < 0) pwr = 0;
    if (pwr >= 15) return;

    /* 冷却中不写：系统重压后立刻再写只会和它的重算节拍互相打架。
     * 文件内容 `写入uptime|冷却秒数`，跨开机（now < at）自动作废。 */
    if (f_exists(g_cool_wait)) {
        char wl[48] = "";
        long wat = 0, wcd = 60;
        if (read_line(g_cool_wait, wl, sizeof wl) == 0) {
            char *sep = strchr(wl, '|');
            wat = strtol(wl, NULL, 10);
            if (sep) {
                wcd = strtol(sep + 1, NULL, 10);
                if (wcd <= 0) wcd = 60;
            }
        }
        long noww = up_ticks();
        if (noww < wat) {
            unlink(g_cool_wait);          /* 重启过，作废 */
        } else if (noww - wat < wcd) {
            return;
        } else {
            unlink(g_cool_wait);
        }
    }

    char b[32];
    snprintf(b, sizeof b, "0\n");
    if (write_str(node, b) == 0) {
        char line[400];
        snprintf(line, sizeof line, "%s|%d|%ld|%ld\n", node, cur, (long)up_ticks(), pwr);
        write_str(g_cool_orig, line);
        g_cool_logged = 0;   /* 刚写下去的就是 0，下一轮别再当成档位变化 */
        log_msg("I", "charge",
                "降流解锁：cool_down %d → 0（电池 %d℃ 电流 %ldmA 功率 %ldW），20 秒后复查",
                cur, bt, iab / 1000, pwr);
    } else if (g_cool_logged != -3) {
        g_cool_logged = -3;
        log_msg("W", "charge", "降流解锁失败：%s 写不进去", node);
    }
}

/* ---------------------------------------------------------------- 阶梯解锁 */
/* 系统 thermal HAL 会按温度写 charge_control_limit / thermal_charging /
 * step_charging。这里压 0 表示不限流；原值备份到 run/unlock.orig，关闭时还原。
 * 刻意不碰 usb/current_max（写它会打断 PD/VOOC 协商）与 cool_down（见 cool_tick）。 */
void unlock_restore(void)
{
    FILE *f = fopen(g_unlock_orig, "r");
    int n = 0;
    if (f) {
        char line[400];
        while (fgets(line, sizeof line, f)) {
            char *bar = strchr(line, '|');
            if (!bar) continue;
            *bar = 0;
            char *val = bar + 1;
            char *e = val + strlen(val);
            while (e > val && (e[-1] == '\n' || e[-1] == '\r')) *--e = 0;
            if (!line[0] || !val[0]) continue;
            if (access(line, F_OK) == 0 && write_str(line, val) == 0) n++;
        }
        fclose(f);
        unlink(g_unlock_orig);
    }
    if (n) log_msg("D", "charge", "阶梯解锁：还原 %d 个节点", n);
}

void unlock_note(const char *path, int cur)
{
    FILE *f = fopen(g_unlock_orig, "r");
    if (f) {
        char line[400];
        int dup = 0;
        while (fgets(line, sizeof line, f)) {
            char *bar = strchr(line, '|');
            if (bar) *bar = 0;
            if (!strcmp(line, path)) { dup = 1; break; }
        }
        fclose(f);
        if (dup) return;
    }
    int fd = open(g_unlock_orig, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644);
    if (fd < 0) return;
    char line[400];
    int m = snprintf(line, sizeof line, "%s|%d\n", path, cur);
    if (write(fd, line, m) < 0) { /* 记录失败不影响限流 */ }
    close(fd);
}

void unlock_tick(void)
{
    static const char *rel[] = {
        "battery/charge_control_limit",
        "battery/thermal_charging",
        "battery/step_charging",
        NULL
    };
    static const char *oplus[] = {
        "battery/thermal_charging",
        "battery/step_charging",
        NULL
    };

    if (g_c.chg_unlock != 1) { unlock_restore(); return; }

    /* 只在充电时动这些节点：没插电时写 0 没有意义，还可能影响下次插电的握手 */
    char st[24] = "";
    batt_status(st, sizeof st);
    if (strcmp(st, "Charging") && strcmp(st, "Full")) return;

    int n = 0;
    static int nowrite_logged = 0;
    char p[MAXPATH + 64];
    for (int i = 0; rel[i]; i++) {
        snprintf(p, sizeof p, "%s/%s", g_ps, rel[i]);
        if (access(p, F_OK) != 0 || access(p, W_OK) != 0) continue;
        int cur = 0;
        if (read_int(p, &cur) < 0) continue;
        if (cur == 0) continue;
        unlock_note(p, cur);
        if (write_str(p, "0\n") != 0) continue;
        /* 回读：只读节点会静默吞掉写入，不回读就会把「没写进去」算成成功 */
        int rb = -1;
        if (read_int(p, &rb) == 0 && rb == 0) n++;
        else if (!nowrite_logged) {
            nowrite_logged = 1;
            log_msg("W", "charge", "阶梯解锁：%s 写不进 0（节点只读或值被拒）", p);
        }
    }
    for (int i = 0; oplus[i]; i++) {
        snprintf(p, sizeof p, "%s/%s", g_oplus, oplus[i]);
        if (access(p, F_OK) != 0 || access(p, W_OK) != 0) continue;
        int cur = 0;
        if (read_int(p, &cur) < 0) continue;
        if (cur == 0) continue;
        unlock_note(p, cur);
        if (write_str(p, "0\n") != 0) continue;
        int rb = -1;
        if (read_int(p, &rb) == 0 && rb == 0) n++;
        else if (!nowrite_logged) {
            nowrite_logged = 1;
            log_msg("W", "charge", "阶梯解锁：%s 写不进 0（节点只读或值被拒）", p);
        }
    }

    /* HAL 可能过一轮又写回去，这里会再压 0；日志按分钟节流 */
    static long last = 0;
    long now = (long)time(NULL);
    if (n > 0 && now - last >= 60) {
        log_msg("I", "charge", "阶梯解锁：%d 个节点写 0（原值备份在 run/unlock.orig）", n);
        last = now;
    }

    /* 写入后 20 秒看一次功率：这些节点是不是真的限流点，只能靠功率验证。
     * 只记日志、不回退——写 0 没有副作用，开关又是用户自己开的。 */
    /* 这里只是进程内的一次性观测，不落盘，用墙钟就够；
     * uptime 在测试 sysroot 里是静态的，推进不了，会把窗口永远卡住。 */
    static long p_at = 0, p_w = 0;
    long up = (long)time(NULL);
    if (n > 0 && p_at == 0) {
        p_at = up;
        long w = cool_pwr_w();
        p_w = w > 0 ? w : 0;
    } else if (p_at > 0 && up >= p_at && up - p_at >= 20) {
        long w = cool_pwr_w();
        if (w < 0) w = 0;
        if (p_w >= 5) {
            if (w < p_w + 1)
                log_msg("W", "charge", "阶梯解锁：写 0 后功率没变化（%ldW→%ldW），本机限流可能不在这些节点上", p_w, w);
            else
                log_msg("I", "charge", "阶梯解锁生效：%ldW→%ldW", p_w, w);
        }
        p_at = 0;
        p_w = 0;
    }
}

/* ---------------------------------------------------------------- 充电快照 */

/* 以前查一次充电问题，要在终端里 cat 七八个节点：usb 电压、电流上限、
 * 电池电流、cool_down、voocchg_ing、charge_technology……
 * 这里一次读齐压成一行，状态一变就落日志，充电中每 10 分钟补一条，
 * 日志自己就是时间线，排查只要一份 log。
 */
char g_chg_last[384];
char g_chg_key[384];
char g_chg_last_st[24];
long g_chg_at;
long g_chg_scan;

int path_num(const char *path, long *out)
{
    char b[48];
    if (read_line(path, b, sizeof b) < 0) return -1;
    char *p = b, *end = NULL;
    while (*p == ' ' || *p == '\t') p++;
    long v = strtol(p, &end, 10);
    if (end == p) return -1;
    *out = v;
    return 0;
}

int ps_num(const char *attr, long *out)
{
    char b[48];
    if (ps_attr(attr, b, sizeof b) < 0) return -1;
    char *p = b, *end = NULL;
    while (*p == ' ' || *p == '\t') p++;
    long v = strtol(p, &end, 10);
    if (end == p) return -1;
    *out = v;
    return 0;
}

int oplus_num(const char *attr, long *out)
{
    char p[MAXPATH + 96];
    snprintf(p, sizeof p, "%s/%s", g_oplus, attr);
    return path_num(p, out);
}

/* bcc_parms 的第 9 段是 mA、第 7 段是 mV，单位固定；但 power_supply 的
 * voltage_now / current_max 各机型不一样：多数报 µV/µA，也有的报 mV/mA
 * （PJD110 之外的机型见过 4000 表示 4.0V）。量级差 1000 倍，靠数值大小判：
 * 小于 20 的千位（即 <20V 或 <20A）先乘 1000，再看结果是否落在合理区间，
 * 这样 0.03V（30000µV）这类空载值不会被误乘。 */
long uv_norm(long v)
{
    if (v <= 0 || v >= 20000) return v;
    long t = v * 1000;
    if (t >= 100000 && t <= 30000000) return t;
    return v;
}

void fmt_uv(long uv, int dec, char *out, size_t n)
{
    if (uv < 0) { snprintf(out, n, "?"); return; }
    if (dec >= 3) snprintf(out, n, "%ld.%03ld", uv / 1000000, (uv % 1000000) / 1000);
    else          snprintf(out, n, "%ld.%02ld", uv / 1000000, (uv % 1000000) / 10000);
}

/* bcc_parms：19 段逗号分隔，第 7 段电芯电压 mV、第 9 段电流 mA。
 * 灭屏后 power_supply 的 current_now 常常停在 0 不刷新，而这里仍在更新。 */
long bcc_current(void)
{
    char b[256];
    char p[MAXPATH + 64];
    snprintf(p, sizeof p, "%s/bcc_parms", g_oplus);
    if (read_line(p, b, sizeof b) < 0) return 0;
    int idx = 0;
    char *s = b;
    long ma = 0;
    for (;;) {
        idx++;
        char *c = strchr(s, ',');
        if (c) *c = 0;
        if (idx == 9) {
            char *e = NULL;
            long v = strtol(s, &e, 10);
            if (e != s) ma = v;
            break;
        }
        if (!c) break;
        s = c + 1;
    }
    return ma;
}

/* 电池电流，统一 µA：bcc 优先，再回退 current_now / bms / current_avg。
 * bcc 绝对值小于 50mA 视为噪声（有的机型第 9 段不是总电流），继续往下找更大的值。 */
/* 有的机型 current_now 报 mA、有的报 µA，判据与 shell 侧 sd_uv_norm 一致：
 * 0 < |v| < 20000 一定是 mA。不归一的话 4000mA 会被当成 4000µA=4mA，
 * 功率算成 0.03W、判重也全错 —— 报 mA 的机型上电流读数等于没有。 */
long ua_norm(long v)
{
    long a = v < 0 ? -v : v;
    if (a > 0 && a < 20000) {
        long t = a * 1000;
        if (t >= 100000 && t <= 30000000) return v < 0 ? -t : t;
    }
    return v;
}

long chg_current(void)
{
    long best = 0, babs = 0;
    long ma = bcc_current();
    if (ma != 0) {
        best = ma * 1000;
        babs = best < 0 ? -best : best;
        if (babs >= 50000) return best;
    }
    long c;
    if (ps_num("current_now", &c) == 0 && c != 0) {
        c = ua_norm(c);
        long a = c < 0 ? -c : c;
        if (a > babs) { best = c; babs = a; }
    }
    char p[MAXPATH + 32];
    snprintf(p, sizeof p, "%s/bms/current_now", g_ps);
    if (path_num(p, &c) == 0 && c != 0) {
        c = ua_norm(c);
        long a = c < 0 ? -c : c;
        if (a > babs) { best = c; babs = a; }
    }
    snprintf(p, sizeof p, "%s/battery/current_avg", g_ps);
    if (path_num(p, &c) == 0 && c != 0) {
        c = ua_norm(c);
        long a = c < 0 ? -c : c;
        if (a > babs) { best = c; babs = a; }
    }
    return best;
}

/* 电流 5 点中值，只为判重和快照分档服务。
 * 欧加机器报的 bcc 电流是瞬时值，充电时在两档之间脉动，直接分档会每轮都"变化"。
 * 充电/放电切换时整组作废，避免插拔瞬间把两种工况掺在一起算。 */
long g_pw_ring[5];
int  g_pw_n = 0;
int  g_pw_st = -1;

long pw_median(long ma, int chg)
{
    int i, j, k;
    long x, v[5];

    if (chg != g_pw_st) { g_pw_n = 0; g_pw_st = chg; }
    if (g_pw_n < 5) {
        g_pw_ring[g_pw_n++] = ma;
    } else {
        for (i = 1; i < 5; i++) g_pw_ring[i - 1] = g_pw_ring[i];
        g_pw_ring[4] = ma;
    }
    k = g_pw_n;
    for (i = 0; i < k; i++) v[i] = g_pw_ring[i];
    /* 排序副本，环形数组本身必须保持插入顺序 */
    for (i = 1; i < k; i++) {
        x = v[i];
        for (j = i - 1; j >= 0 && v[j] > x; j--) v[j + 1] = v[j];
        v[j + 1] = x;
    }
    return v[k / 2];
}

/* 输入侧实测电流（µA）。usb/current_max 是充电器能力上限，不是实际输入；
 * 日志里只写 imax 会让人以为一直卡在 2A 没上去。 */
long chg_input(void)
{
    static const char *cand[] = { "usb/current_now", "usb/input_current_now",
                                  "usb/current_avg", "usb_input/current_now", NULL };
    char p[MAXPATH];
    long best = 0;
    for (int i = 0; cand[i]; i++) {
        long v;
        snprintf(p, sizeof p, "%s/%s", g_ps, cand[i]);
        if (path_num(p, &v) < 0 || v == 0) continue;
        v = uv_norm(v);
        if (v < 0) v = -v;
        if (v > best) best = v;
    }
    return best > 0 ? best : -1;
}

/* 组装一行充电现场。sig 非空时同时输出判重签名：
 * 电量按 5%、温度按 2℃ 归并，未充电时只比它，避免电压抖几十 mV 就落一条。 */
void chg_line(char *out, size_t n, char *sig, size_t sn)
{
    long vusb = -1, imax = -1, vbat = -1, ibat = -1;
    long cool = -1, vooc = -1, tech = -1, cap = -1;
    long vmax = -1, iusb = -1, online = -1;
    char type[32] = "", rtype[32] = "", st[32] = "?";
    char p[MAXPATH + 96];
    char a[24], b2[24], b3[24];

    batt_status(st, sizeof st);
    ps_num("capacity", &cap);
    ps_num("voltage_now", &vbat);
    ibat = chg_current();
    snprintf(p, sizeof p, "%s/usb/voltage_now", g_ps);
    path_num(p, &vusb);
    snprintf(p, sizeof p, "%s/usb/current_max", g_ps);
    path_num(p, &imax);
    snprintf(p, sizeof p, "%s/usb/voltage_max", g_ps);
    path_num(p, &vmax);
    snprintf(p, sizeof p, "%s/usb/type", g_ps);
    if (read_line(p, type, sizeof type) < 0) type[0] = 0;
    for (char *q = type; *q; q++) if (*q == '\n' || *q == '\r') *q = 0;
    snprintf(p, sizeof p, "%s/usb/real_type", g_ps);
    if (read_line(p, rtype, sizeof rtype) < 0) rtype[0] = 0;
    for (char *q = rtype; *q; q++) if (*q == '\n' || *q == '\r') *q = 0;
    snprintf(p, sizeof p, "%s/usb/online", g_ps);
    if (path_num(p, &online) < 0) {
        snprintf(p, sizeof p, "%s/usb/present", g_ps);
        path_num(p, &online);
    }
    oplus_num("cool_down", &cool);
    oplus_num("voocchg_ing", &vooc);
    oplus_num("charge_technology", &tech);

    /* 有的机型 voltage_now / current_max 报 mV/mA，不归一会让 vbat 显示成
     * 0.004V、判重功率恒 0。 */
    vbat = uv_norm(vbat);
    vusb = uv_norm(vusb);
    imax = uv_norm(imax);
    vmax = uv_norm(vmax);
    iusb = chg_input();

    int bt = batt_temp_ps();

    fmt_uv(vusb, 2, a, sizeof a);
    fmt_uv(imax, 2, b2, sizeof b2);
    fmt_uv(vbat, 3, b3, sizeof b3);
    char tb[16], ib[24], ibs[24], pins[16] = "?", pbs[16] = "?";
    if (bt >= 0) snprintf(tb, sizeof tb, "%d℃", bt);
    else snprintf(tb, sizeof tb, "?");
    if (ibat != -1) snprintf(ib, sizeof ib, "%ldmA", ibat / 1000);
    else snprintf(ib, sizeof ib, "?");
    if (iusb > 0) snprintf(ibs, sizeof ibs, "%.2f", (double)iusb / 1e6);
    else snprintf(ibs, sizeof ibs, "?");
    if (iusb > 0 && vusb > 0) snprintf(pins, sizeof pins, "%.1f", (double)iusb * (double)vusb / 1e12);
    if (ibat != -1 && vbat > 0) {
        long iabs = ibat < 0 ? -ibat : ibat;
        /* 双电芯：电压单芯口径，功率乘芯数（与 cool_pwr_w 同规则） */
        long n = 1;
        if (vbat < 6000000) {
            int c = cells_count();
            if (c >= 2) n = c;
        }
        snprintf(pbs, sizeof pbs, "%.1f", (double)iabs * (double)vbat * (double)n / 1e12);
    }
    snprintf(out, n,
             "vusb=%sV iusb=%sA imax=%sA vbat=%sV ibat=%s pin=%sW pb=%sW %ld%% %s cool=%ld vooc=%ld tech=%ld type=%s rtype=%s scr=%d cells=%d status=%s",
             a, ibs, b2, b3, ib, pins, pbs,
             cap, tb,
             cool, vooc, tech, type[0] ? type : "?", rtype[0] ? rtype : "?", g_screen_on, cells_count(), st);
    if (sig && sn) {
        /* 判重不看 vbat/ibat 瞬时值：bcc 电流会在两档间脉动（4.4V 电芯 ~60mΩ 内阻，
         * ±600mA 正好对应 ±40mV），按 100mV/200mA 分档照样每轮跨档，日志被灌成 3 秒一条。
         * 改用 5 点中值功率分档（1W），脉动滤掉，真实降档依然跨档。 */
        long pwk = 0;
        if (ibat != -1 && vbat > 0) {
            long ibm = ibat < 0 ? -ibat / 1000 : ibat / 1000;
            int chg = strstr(st, "Charging") || !strcmp(st, "Full") ? 1 : 0;
            ibm = pw_median(ibm, chg);
            pwk = ibm * vbat / 1000000000L;
        }
        snprintf(sig, sn,
                 "st=%s pw=%ldW cap=%ld bt=%d usb=%ld imax=%s type=%s cool=%ld vooc=%ld tech=%ld scr=%d",
                 st, pwk, cap < 0 ? 0 : cap / 5 * 5, bt < 0 ? 0 : bt / 2 * 2,
                 vusb > 0 ? (vusb + 500000) / 1000000 : -1, b2, type[0] ? type : "?", cool, vooc, tech,
                 g_screen_on);
    }
}

void chg_snapshot(int charging)
{
    char line[384], sig[384], st[32] = "?";
    long now = (long)time(NULL);

    /* 1 级是「事件」：插电/停充/每 10 分钟的快照本来就属于事件，锁在 2 级
     * 等于用户默认配置下日志里完全没有功率（3.1.13 的 PLG110 那份 [chg] 为 0）。 */
    if (g_c.log_level < 1) return;
    /* 没充电时降频，省得空跑读一堆节点 */
    if (!charging && now - g_chg_scan < 30) return;
    g_chg_scan = now;

    batt_status(st, sizeof st);
    chg_line(line, sizeof line, sig, sizeof sig);
    const char *key = sig;

    const char *why = g_chg_key[0] ? "变化" : "首帧";
    if (strcmp(g_chg_last_st, st)) {
        snprintf(g_chg_last_st, sizeof g_chg_last_st, "%s", st);
        why = g_chg_key[0] ? (charging ? "插电" : "停充") : "首帧";
    }

    if (!strcmp(key, g_chg_key)) {
        /* 值没变就只在充电中每 10 分钟补一条，避免刷屏 */
        if (charging && now - g_chg_at >= 600) {
            log_msg("I", "chg", "定时 %s", line);
            g_chg_at = now;
        }
        return;
    }
    log_msg("I", "chg", "%s %s", why, line);
    snprintf(g_chg_key, sizeof g_chg_key, "%s", key);
    snprintf(g_chg_last, sizeof g_chg_last, "%s", line);
    g_chg_at = now;
}

