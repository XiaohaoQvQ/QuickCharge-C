#include "qcmon.h"

/* ------------------------------------------------------------------ UFCS */

/* 全量对应 lib/feat/ufcs.sh。四个状态文件（lease/hold/cool/soft）格式与 shell 一致，
 * 两版可以互相接手：C 版退出后 shell 守护能直接读这些残留。 */

char g_uf_dir[MAXPATH];
char g_uf_proto[8] = "";
int g_uf_on = 0, g_uf_ma = 0, g_uf_val = 0, g_uf_eff = 0;
int g_uf_ua = -1, g_uf_miss = 0, g_uf_revive = 0;
int g_uf_pmiss = 0, g_uf_stmiss = 0;
int g_uf_vusb_mv = 0;

int uf_auto_on(void) { return g_c.ufcs_auto != 0; }
int uf_tmax(void) { return g_c.ufcs_t; }

int uf_locate(const char *p)
{
    const char *up = !strcmp(p, "pps") ? "PPS" : "UFCS";
    char d[MAXPATH + 64], f[MAXPATH + 64];
    const char *suf[] = { "_CURR", "", "_curr", NULL };
    for (int s = 0; suf[s]; s++) {
        snprintf(d, sizeof d, "%s/%s%s", g_votable, up, suf[s]);
        snprintf(f, sizeof f, "%s/force_val", d);
        if (access(f, F_OK) == 0) { snprintf(g_uf_dir, sizeof g_uf_dir, "%s", d); return 0; }
    }
    DIR *dp = opendir(g_votable);
    if (!dp) return -1;
    struct dirent *e;
    int rc = -1;
    while ((e = readdir(dp))) {
        if (e->d_name[0] == '.') continue;
        snprintf(d, sizeof d, "%s/%s", g_votable, e->d_name);
        snprintf(f, sizeof f, "%s/force_val", d);
        if (access(f, F_OK) != 0) continue;
        char low[128];
        size_t i = 0;
        for (; e->d_name[i] && i < sizeof low - 1; i++) low[i] = (char)tolower((unsigned char)e->d_name[i]);
        low[i] = 0;
        if (!strcmp(p, "ufcs") && !strstr(low, "ufcs")) continue;
        if (!strcmp(p, "pps") && !strstr(low, "pps")) continue;
        snprintf(g_uf_dir, sizeof g_uf_dir, "%s", d);
        rc = 0;
        break;
    }
    closedir(dp);
    return rc;
}

/* 票值统一成 mA。>12A 只可能是 µA：见过一次就落盘锁死，重启后不用再等一次大票值 */
int uf_read(void)
{
    char p[MAXPATH + 64], b[64];
    snprintf(p, sizeof p, "%s/force_val", g_uf_dir);
    if (path_str(p, b, sizeof b) < 0) return -1;
    char *e = NULL;
    long v = strtol(b, &e, 10);
    if (e == b || v < 0) return -1;

    if (g_uf_ua != 1) {
        snprintf(p, sizeof p, "%s/ufcs.unit", g_data);
        char u[8] = "";
        if (path_str(p, u, sizeof u) == 0 && !strcmp(u, "ua")) g_uf_ua = 1;
    }
    if (v > 12000) {
        g_uf_ua = 1;
        snprintf(p, sizeof p, "%s/ufcs.unit", g_data);
        write_str(p, "ua\n");
    }
    g_uf_val = (int)(g_uf_ua == 1 ? v / 1000 : v);
    return 0;
}

/* 系统当前真正生效的票值在 status 的 effective 行（type=Min 仲裁结果）。
 * force_val 只是"待写入的强制槽"，没人接管时恒为 0，绝不能当额度用。
 * 解析 effective=... v=NNNN 的 NNNN，按 uf_read 同口径换算成 mA 放 g_uf_eff。 */
static int uf_effective(void)
{
    char p[MAXPATH + 64], line[256];
    snprintf(p, sizeof p, "%s/status", g_uf_dir);
    FILE *fp = fopen(p, "re");
    if (!fp) return -1;
    int v = -1;
    while (fgets(line, sizeof line, fp)) {
        char *seg = strstr(line, "effective=");
        if (!seg) continue;
        /* 只在 effective= 之后的片段里找，且优先认独立成字段的 v=NNNN */
        char *q = strstr(seg, " v=");
        if (q) q += 1;                    /* 指到 'v' */
        else { q = strstr(seg, "v="); if (!q) continue; }
        char *e = NULL;
        long n = strtol(q + 2, &e, 10);
        if (e != q + 2 && n >= 0) { v = (int)n; break; }
    }
    fclose(fp);
    if (v < 0) return -1;
    if (v > 12000) v /= 1000;   /* 与 uf_read 同口径：>12A 只可能是 uA */
    g_uf_eff = v;
    return 0;
}

int uf_put(int ma)
{
    char p[MAXPATH + 64], b[32];
    if (g_uf_ua < 0) uf_read();
    long v = g_uf_ua == 1 ? (long)ma * 1000 : ma;
    snprintf(p, sizeof p, "%s/force_val", g_uf_dir);
    snprintf(b, sizeof b, "%ld\n", v);
    return write_str(p, b);
}

int uf_active(void)
{
    char p[MAXPATH + 64], b[16];
    snprintf(p, sizeof p, "%s/force_active", g_uf_dir);
    if (path_str(p, b, sizeof b) < 0) return 0;
    return !strcmp(b, "1");
}

int uf_vusb(void)
{
    char p[MAXPATH + 64];
    long v = -1;
    snprintf(p, sizeof p, "%s/voltage_now", g_oplus_usb);
    if (path_num(p, &v) < 0) {
        snprintf(p, sizeof p, "%s/usb/voltage_now", g_ps);
        path_num(p, &v);
    }
    v = uv_norm(v);
    if (v >= 4000000) { g_uf_vusb_mv = (int)(v / 1000); return 0; }
    return -1;
}

int uf_batt_mv(int *out)
{
    char p[MAXPATH + 64];
    long v = -1;
    snprintf(p, sizeof p, "%s/battery/voltage_now", g_ps);
    if (path_num(p, &v) < 0) {
        snprintf(p, sizeof p, "%s/bms/voltage_now", g_ps);
        path_num(p, &v);
    }
    v = uv_norm(v);
    if (v < 2500000) return -1;
    v /= 1000;
    /* 双电芯机型报整包 7~9V：折半，否则会被 2500~5000 的窗口整条拒掉 */
    if (v > 5000 && v <= 10000 && cells_count() == 2) v /= 2;
    if (v < 2500 || v > 5000) return -1;
    *out = (int)v;
    return 0;
}

int uf_next(int ma, int mv, int *out)
{
    int tgt = g_c.ufcs_mv;
    int err = tgt - mv;
    /* 端电压 = OCV + I×R，双芯串联 R 约 50mΩ：6A 时 IR 抬升能到 300mV。
     * 所以「超目标」必须快降（-1mV 约 -10mA，单拍最多 -3000），慢降追不上电压上涨——
     * 3.2.43 每拍只降几十 mA，5 分钟被顶到 4578mV 触发红线，撤票后 8W 锁死到拔线。 */
    if (err <= 50 && err >= -50) { *out = ma; return 0; }
    int raw;
    if (err < 0) {
        raw = err * 10;
        if (raw < -3000) raw = -3000;
    } else {
        /* 升流保持温和：宁可慢一点，也别自己把电压顶上去 */
        raw = err / 4;
        if (raw > 200) raw = 200;
    }
    raw += ma;
    if (raw < 800) raw = 800;
    if (raw > 6000) raw = 6000;
    *out = raw;
    return 0;
}

void uf_mark(const char *path, int win)
{
    char b[48];
    snprintf(b, sizeof b, "%d %d\n", up_ticks(), win);
    write_str(path, b);
}

int uf_window_ok(const char *path, int def)
{
    FILE *f = fopen(path, "r");
    if (!f) return 1;
    char b[64];
    if (!fgets(b, sizeof b, f)) { fclose(f); return 1; }
    fclose(f);
    long t = strtol(b, NULL, 10);
    char *sp = strchr(b, ' ');
    int w = def;
    if (sp) {
        int v = atoi(sp + 1);
        if (v > 0) w = v;
    }
    long now = up_ticks();
    /* now < t 说明这个文件是上一次开机写的（uptime 归零），直接作废。
     * 否则 now-t 是负数，「够了」永远不成立，重启后能卡上几小时。 */
    if (now < t) { unlink(path); return 1; }
    return (now - t) >= w;
}

void uf_release(const char *why)
{
    if (access(g_uf_lease, F_OK) != 0) { g_uf_on = 0; return; }
    char b[128] = "", proto[8] = "ufcs";
    long orig = 0, start = 0;
    FILE *f = fopen(g_uf_lease, "r");
    if (f) {
        if (fgets(b, sizeof b, f)) {
            char *sp = strchr(b, ' ');
            if (sp) {
                *sp = 0;
                snprintf(proto, sizeof proto, "%s", b);
                char *sp2 = strchr(sp + 1, ' ');
                if (sp2) *sp2 = 0;
                orig = strtol(sp + 1, NULL, 10);
                start = sp2 ? strtol(sp2 + 1, NULL, 10) : orig;  /* 两字段旧格式 */
            }
        }
        fclose(f);
    }

    if (uf_locate(proto) == 0) {
        /* 先读当前值再关 active：关掉后驱动常把 force_val 归 0，那时再也比不出「现在更大」 */
        long now = 0;
        if (uf_read() == 0) now = g_uf_val;
        char p[MAXPATH + 64];
        snprintf(p, sizeof p, "%s/force_active", g_uf_dir);
        write_str(p, "0\n");
        if (orig >= 0) {
            long v = g_uf_ua == 1 ? orig * 1000 : orig;
            /* 原值是 0 也要写回去：留着模块抬上去的值，下次接管会把它当成系统额度 */
            if (now != orig) {
                snprintf(p, sizeof p, "%s/force_val", g_uf_dir);
                char nb[32];
                snprintf(nb, sizeof nb, "%ld\n", v);
                write_str(p, nb);
            }
        }
    }
    unlink(g_uf_lease);
    unlink(g_uf_state_f);
    g_uf_on = 0; g_uf_ma = 0; g_uf_miss = 0;
    g_uf_revive = 0; g_uf_pmiss = 0; g_uf_stmiss = 0;
    if (why && *why) log_msg("I", "charge", "UFCS 交还：%s", why);
}

void uf_note_soft(const char *msg)
{
    long old = 0;
    FILE *f = fopen(g_uf_soft, "r");
    if (f) { if (fscanf(f, "%ld", &old) != 1) old = 0; fclose(f); }
    long now = up_ticks();
    if (now > 0 && old > 0 && now - old < 600) return;
    log_msg("I", "charge", "%s", msg);
}

int uf_charging(void)
{
    char st[32];
    batt_status(st, sizeof st);
    if (strstr(st, "Charging") || !strcmp(st, "Full")) return 1;
    long i = chg_current();
    if (i <= -300000) return 1;   /* chg_current 单位 µA，-300mA 才算在充 */
    return 0;
}

int uf_engage(const char *p)
{
    if (uf_locate(p) < 0) return -1;
    char f[MAXPATH + 64];
    snprintf(f, sizeof f, "%s/force_val", g_uf_dir);
    if (access(f, W_OK) != 0) return -1;
    /* 拔线或刚插上还没协商出 5V：此刻票值必然是 0，不能当成「额度太小」记退避 */
    if (uf_vusb() < 0) return -1;
    /* 高电量不接管：原厂在这个区间本来就收流，接管只会把电流压得更低
     * （71% 实测：接管后 3.9W，不接管 15.9W）。70% 以上接管没有收益，只有副作用。 */
    {
        long cap = 0;
        if (ps_num("capacity", &cap) == 0 && cap >= 70) return 0;
    }
    if (uf_read() < 0) {
        uf_note_soft("UFCS 票值读不到，暂不接管（2 分钟后重试）");
        uf_mark(g_uf_soft, 120);
        return -1;
    }
    int orig = g_uf_val;      /* 接管前强制槽的真实值，交还时要原样写回 */
    int start = orig;         /* 起点：可能来自 effective，与 orig 不是一回事 */
    if (orig < 800) {
        /* force_val=0 是"无人强制"的常态，不等于系统额度为 0；真实额度在
         * status 的 effective 行。拿它当起点，否则这台机永远卡在门外不接管。 */
        if (uf_effective() == 0 && g_uf_eff >= 800) {
            /* 额度本来就够（>=3000）说明系统愿意给，别插手：原厂会按电量、温度合理收流，
             * 模块强行拉满只会把电压顶到红线，或把电流压得比原厂还低（71% 实测 3.9W）。
             * 只有额度被 voter 压到 3000 以下时，接管才有意义。 */
            if (g_uf_eff >= 3000) {
                char msg[96];
                snprintf(msg, sizeof msg, "UFCS 额度 %dmA 由系统自管，不接管", g_uf_eff);
                uf_note_soft(msg);
                uf_mark(g_uf_soft, 300);
                return -1;
            }
            start = g_uf_eff;
            if (start > 6000) start = 6000;   /* 与 uf_next 上限对齐，首拍不过冲 */
        } else {
            char msg[96];
            snprintf(msg, sizeof msg, "UFCS 票值 %dmA、effective 均过小，暂不接管（20 秒后重试）", orig);
            uf_note_soft(msg);
            uf_mark(g_uf_soft, 20);
            return -1;
        }
    }
    g_uf_ma = start;
    snprintf(g_uf_proto, sizeof g_uf_proto, "%s", p);
    {
        /* 三字段：路径、接管前真实值、起点。原值单独存——接管前 force_val 可能就是 0，
         * 若把 effective 当原值写进租约，交还时会在强制槽里留个几百上千的残值，
         * 下次接管读到它 >=800 就绕过「额度够就不接管」的判断。 */
        char b[80];
        snprintf(b, sizeof b, "%s %d %d\n", p, orig, start);
        write_str(g_uf_lease, b);
    }
    if (uf_put(g_uf_ma) < 0) {
        unlink(g_uf_lease);
        write_str(g_uf_hold, "1\n");
        log_msg("W", "charge", "UFCS 节点写不进，本次开机不再尝试");
        return -1;
    }
    /* 回读校验：内核可能按自己的单位解读或直接吞掉，票值变小就先撤 */
    if (uf_read() < 0 || g_uf_val < g_uf_ma * 9 / 10) {
        char p2[MAXPATH + 64];
        snprintf(p2, sizeof p2, "%s/force_active", g_uf_dir);
        write_str(p2, "0\n");
        if (g_uf_ua < 0) uf_read();
        uf_put(orig);
        unlink(g_uf_lease);
        write_str(g_uf_hold, "1\n");
        uf_mark(g_uf_cool, 300);
        log_msg("W", "charge", "UFCS 票值未被接受（写 %dmA），已撤销", g_uf_ma);
        return -1;
    }
    {
        char p2[MAXPATH + 64];
        snprintf(p2, sizeof p2, "%s/force_active", g_uf_dir);
        write_str(p2, "1\n");
    }
    g_uf_on = 1;
    /* UFCS 一接管，亮屏 FCC 必须立刻放手：两套限流同时压会互相拉扯 */
    if (access(g_scr_orig, F_OK) == 0) {
        scr_release();
        log_msg("D", "charge", "UFCS 接管后释放亮屏 FCC");
    }
    g_uf_miss = 0; g_uf_revive = 0; g_uf_pmiss = 0; g_uf_stmiss = 0;
    unlink(g_uf_soft);
    {
        char b[64];
        snprintf(b, sizeof b, "%s %d %d\n", p, g_uf_ma, g_c.ufcs_mv);
        write_str(g_uf_state_f, b);
    }
    log_msg("I", "charge", "UFCS 接管：协议=%s 起点=%dmA 目标=%dmV", p, g_uf_ma, g_c.ufcs_mv);
    return 0;
}

/* 掉功率现场：票值、force_active、FCC 当前值、lease 是否在手 */
void pwr_detail(char *out, size_t n)
{
    char fv[24] = "?", fa[24] = "?", fcc[24] = "?";
    const char *lease = access(g_uf_lease, F_OK) == 0 ? "on" : "-";
    if (g_uf_dir[0]) {
        char p[MAXPATH + 64], b[32];
        snprintf(p, sizeof p, "%s/force_val", g_uf_dir);
        if (path_str(p, b, sizeof b) == 0) snprintf(fv, sizeof fv, "%s", b);
        snprintf(p, sizeof p, "%s/force_active", g_uf_dir);
        if (path_str(p, b, sizeof b) == 0) snprintf(fa, sizeof fa, "%s", b);
    }
    char node[64];
    if (scr_fcc_node(node, sizeof node) == 0) {
        char b[32];
        if (path_str(node, b, sizeof b) == 0) snprintf(fcc, sizeof fcc, "%s", b);
    }
    snprintf(out, n, "vote=%s/%s fcc=%s lease=%s", fv, fa, fcc, lease);
}

void uf_tick(void)
{
    /* 电压红线锁存期间不再接管：撤票后马上重夺，等于红线没拉 */
    if (f_exists(g_ovp_hold)) return;

    proto_forget();
    proto_resolve();
    const char *p = g_proto;

    if (access(g_uf_lease, F_OK) == 0) {
        if (strcmp(p, "ufcs") && strcmp(p, "pps")) {
            /* 切应用、亮屏重协商时协议判定会抖一两拍：抖完还回来就继续守着 */
            g_uf_pmiss++;
            if (g_uf_pmiss < 4) return;
            uf_release("协议已变");
            return;
        }
        g_uf_pmiss = 0;
        g_uf_on = 1;
        if (!uf_charging()) {
            g_uf_stmiss++;
            if (g_uf_stmiss >= 3) uf_release("不在充电");
            return;
        }
        g_uf_stmiss = 0;

        int rv = -1000;
        {
            int zi;
            if (pick_batt_zone(&zi) == 0) batt_best(zi, &rv);
        }
        if (uf_tmax() > 0 && rv > -100 && rv >= uf_tmax()) {
            uf_release("电池过温");
            uf_mark(g_uf_cool, 300);
            return;
        }
        if (uf_locate(p) < 0) { uf_release("节点消失"); return; }
        {
            char ap[MAXPATH + 64];
            snprintf(ap, sizeof ap, "%s/force_active", g_uf_dir);
            if (access(ap, F_OK) == 0 && !uf_active()) {
                /* 系统会把票权收回去再还：连丢三拍算一次真收回，重夺四次才交还 */
                g_uf_miss++;
                write_str(ap, "1\n");
                if (g_uf_miss >= 3) {
                    g_uf_miss = 0;
                    g_uf_revive++;
                    if (g_uf_revive >= 4) {
                        g_uf_revive = 0;
                        uf_release("系统连续收回票权");
                        uf_mark(g_uf_cool, 60);
                        return;
                    }
                    log_msg("I", "charge", "票权被系统收回，重夺第 %d 次", g_uf_revive);
                }
            } else {
                g_uf_miss = 0;
                g_uf_revive = 0;
            }
        }
        int mv;
        if (uf_batt_mv(&mv) < 0) return;
        /* 逼近红线就别再指望 P 控制慢慢追：票值直接压到 1500，让 IR 抬升立刻消失。
         * 真到硬线附近主动交还（带冷却、不写 ovp.hold），比 OVP 锁存到拔线温和。 */
        {
            int warn = g_c.ovp_mv;
            if (warn < 4300 || warn > 4650) warn = OVP_WARN_DEF;
            if (mv >= warn - 35) {
                uf_release("端电压逼近红线");
                uf_mark(g_uf_cool, 60);
                return;
            }
            if (mv >= g_c.ufcs_mv + 120 && g_uf_ma > 1500) {
                g_uf_ma = 1500;
                if (uf_put(g_uf_ma) == 0) {
                    char b[64];
                    snprintf(b, sizeof b, "%s %d %d\n", p, g_uf_ma, mv);
                    write_str(g_uf_state_f, b);
                    log_msg("I", "charge", "UFCS 逼近红线：端电压 %dmV，票值压到 1500mA", mv);
                    return;
                }
                uf_release("票值写不进");
                return;
            }
        }
        /* 还在恒流段就守住票值：仲裁改小 force_val 会悄悄掉档 */
        if (mv < g_c.ufcs_mv - 80 && uf_read() == 0 && g_uf_val < g_uf_ma)
            uf_put(g_uf_ma);
        int nx;
        uf_next(g_uf_ma, mv, &nx);
        if (nx == g_uf_ma) return;
        g_uf_ma = nx;
        if (uf_put(g_uf_ma) < 0) { uf_release("票值写不进"); return; }
        {
            char b[64];
            snprintf(b, sizeof b, "%s %d %d\n", p, g_uf_ma, mv);
            write_str(g_uf_state_f, b);
        }
        return;
    }

    if (!uf_auto_on()) return;
    if (access(g_uf_hold, F_OK) == 0) return;
    if (strcmp(p, "ufcs") && strcmp(p, "pps")) return;
    /* 只在亮屏接管：息屏系统本来就给满，插一脚反而提前收流 */
    if (!g_screen_on) return;
    if (!uf_charging()) return;
    int rv = -1000, zi;
    if (pick_batt_zone(&zi) == 0) batt_best(zi, &rv);
    if (uf_tmax() > 0 && rv > -100 && rv >= uf_tmax()) return;
    if (!uf_window_ok(g_uf_cool, 300)) return;
    if (!uf_window_ok(g_uf_soft, 120)) return;
    uf_engage(p);
}

void uf_recover(void)
{
    unlink(g_uf_hold);
    if (access(g_uf_lease, F_OK) == 0) uf_release("启动自检");
}

/* 输入档位：1=5V 2=9V 3=高压直充（>10V）0=读不到 */
int vband(long v)
{
    if (v >= 10000000) return 3;
    if (v >= 7000000) return 2;
    if (v >= 4000000) return 1;
    return 0;
}

void vtxt(long v, char *out, size_t n)
{
    if (v <= 0) { snprintf(out, n, "?V"); return; }
    long t = (v + 50000) / 100000;
    snprintf(out, n, "%ld.%ldV", t / 10, t % 10);
}

/* 掉功率/掉压事件：2 秒一采，只记不改 */
int g_pwr_prev = 0, g_pwr_low = 0, g_pwr_band = 0, g_pwr_vprev = 0;
int g_pwr_stmiss = 0, g_pwr_drop_at = 0, g_vdrop_at = 0;

void pwr_drop_watch(void)
{
    char st[32] = "";
    long ibat = chg_current();
    int chg = 0;

    batt_status(st, sizeof st);
    if (strstr(st, "Charging") || !strcmp(st, "Full")) chg = 1;
    else if (ibat <= -300000) chg = 1;   /* 插电头两秒 status 还没翻过来（µA） */

    if (!chg) {
        g_pwr_stmiss++;
        if (g_pwr_stmiss >= 2) {
            g_pwr_prev = 0; g_pwr_low = 0; g_pwr_band = 0; g_pwr_vprev = 0;
        }
        return;
    }
    g_pwr_stmiss = 0;

    char p[MAXPATH + 64];
    long vusb = -1, imax = -1;
    snprintf(p, sizeof p, "%s/voltage_now", g_oplus_usb);
    path_num(p, &vusb);
    vusb = uv_norm(vusb);
    snprintf(p, sizeof p, "%s/current_max", g_oplus_usb);
    if (path_num(p, &imax) == 0) {
        if (imax > 100000) imax /= 1000;
    } else imax = -1;

    int band = vband(vusb);
    int pband = g_pwr_band;
    if (band >= 1) { g_pwr_band = band; g_pwr_vprev = (int)vusb; }
    if (band >= 1 && pband >= 2 && band < pband) {
        long now = up_ticks();
        if (now - g_vdrop_at >= 30) {
            g_vdrop_at = (int)now;
            long cool = -1;
            int bt = -1000;
            snprintf(p, sizeof p, "%s/cool_down", g_oplus);
            path_num(p, &cool);
            {
                int zi, tv;
                if (pick_batt_zone(&zi) == 0 && batt_best(zi, &tv) == 0) bt = tv;
            }
            char a[16], b[16], d[96];
            vtxt(g_pwr_vprev, a, sizeof a);
            vtxt(vusb, b, sizeof b);
            pwr_detail(d, sizeof d);
            log_msg("W", "charge", "输入降档 %s→%s imax=%ldmA batt=%ld℃ cool=%ld uf=%s %s",
                    a, b, imax > 0 ? imax / 1000 : -1,
                    bt > -100 ? bt : -1, cool, g_uf_on ? "on" : "off", d);
        }
    }

    long vbat = -1;
    snprintf(p, sizeof p, "%s/battery/voltage_now", g_ps);
    if (path_num(p, &vbat) < 0) {
        snprintf(p, sizeof p, "%s/bms/voltage_now", g_ps);
        path_num(p, &vbat);
    }
    vbat = uv_norm(vbat);
    if (vbat < 0 || ibat == -1) return;
    if (ibat < 0) ibat = -ibat;
    int pb = (int)(ibat * vbat / 1000000000000L);

    int prev = g_pwr_prev;
    g_pwr_prev = pb;
    if (prev >= 12 && pb <= prev / 2) {
        long now = up_ticks();
        if (now - g_pwr_drop_at >= 30) {
            g_pwr_drop_at = (int)now;
            long cool = -1;
            int bt = -1000;
            snprintf(p, sizeof p, "%s/cool_down", g_oplus);
            path_num(p, &cool);
            {
                int zi, tv;
                if (pick_batt_zone(&zi) == 0 && batt_best(zi, &tv) == 0) bt = tv;
            }
            char a[16], d[96];
            vtxt(vusb, a, sizeof a);
            pwr_detail(d, sizeof d);
            log_msg("W", "charge", "掉功率 %dW→%dW vusb=%s imax=%ldmA batt=%ld℃ cool=%ld uf=%s %s",
                    prev, pb, a, imax > 0 ? imax / 1000 : -1,
                    bt > -100 ? bt : -1, cool, g_uf_on ? "on" : "off", d);
        }
        g_pwr_low = 1;
    } else if (pb >= 12 && g_pwr_low) {
        g_pwr_low = 0;
        log_msg("I", "charge", "功率恢复 %dW", pb);
    }
}

