#include "qcmon.h"

/* ------------------------------------------------------------------ 温区 */

/* 与 sd_zone_is_not_temp 一致：这些不是温度节点 */
int is_not_temp(const char *t)
{
    if (!t || !*t) return 0;
    if (strstr(t, "hw-trip") || strstr(t, "hw_trip")) return 1;
    if (strstr(t, "bcl-lvl") || strstr(t, "bcl_lvl")) return 1;
    if (strstr(t, "ibat-lvl") || strstr(t, "ibat_lvl")) return 1;
    if (!strncmp(t, "vbat", 4) || !strncmp(t, "vbatt", 5)) return 1;
    return 0;
}

/* 与 sd_zone_is_hot_load 一致：充电器/无线/功放这类热点，不参与伪装 */
int is_hot_load(const char *t)
{
    if (!t || !*t) return 0;
    size_t n = strlen(t);
    if (n >= 2 && !strcmp(t + n - 2, "pa")) return 1;
    if (n >= 3 && !strcmp(t + n - 3, "_pa")) return 1;
    if (strstr(t, "wifi") || strstr(t, "wlan")) return 1;
    if (strstr(t, "mtktswmt") || strstr(t, "mtktsbtsmdpa")) return 1;
    return 0;
}

int cls_of(const char *t)
{
    if (!t || !*t) return C_OTHER;
    if (is_not_temp(t)) return C_OTHER;
    if (strstr(t, "batt") || strstr(t, "Batt")) return C_BATTERY;
    if (strstr(t, "shell") || strstr(t, "Shell") || strstr(t, "back") ||
        strstr(t, "case") || strstr(t, "skin") || strstr(t, "cover") ||
        strstr(t, "frame")) return C_SHELL;
    if (strstr(t, "cpu") || strstr(t, "CPU") || strstr(t, "cpullc") ||
        strstr(t, "cpuss") || strstr(t, "gpu") || strstr(t, "GPU") ||
        strstr(t, "ddr") || strstr(t, "mtktsap") || strstr(t, "mtktsabb") ||
        strstr(t, "tzts") || strstr(t, "tsen_max") || strstr(t, "soc") ||
        strstr(t, "Soc") || !strncmp(t, "ap", 2) || strstr(t, "ap0")) return C_CORE;
    /* wifi_pa / pa_therm 这类：shell 侧 sd_zone_class 有 `*_pa` 规则判 board，
     * 这里一直漏着，落到 C_OTHER，于是 noncore 伪装会把 PA 温度也钉死。
     * 放在 core 之后 —— cpu_pa 先被上面命中，仍按 core 处理（与 shell 一致）。 */
    {
        size_t n = strlen(t);
        if (n >= 3 && !strcmp(t + n - 3, "_pa")) return C_BOARD;
    }
    if (strstr(t, "xo-therm") || strstr(t, "xtherm") || strstr(t, "pmic") ||
        strstr(t, "charger") || strstr(t, "board") || strstr(t, "sys-therm") ||
        strstr(t, "mtktspa") || strstr(t, "mtktswmt") || strstr(t, "mtktsbtsmdpa") ||
        !strcmp(t, "pa") || strstr(t, "pm") ) {
        /* pm 开头的 *_tz 也要算 board，但不能把 "pmic" 之外的杂项吞掉 */
        if (!strcmp(t, "pa") || strstr(t, "therm") || strstr(t, "pmic") ||
            strstr(t, "charger") || strstr(t, "board") || strstr(t, "mtkts") ||
            strstr(t, "pm8") || strstr(t, "pmr") || strstr(t, "pm5") ||
            strstr(t, "pm6") || strstr(t, "pm7")) return C_BOARD;
    }
    return C_OTHER;
}

/* 伪装作用域，与 sd_zone_in_scope 一致 */
int in_scope(const char *t, int scope)
{
    if (is_not_temp(t)) return 0;
    int c = cls_of(t);
    switch (scope) {
        case SC_CORE:
            return c == C_CORE;
        case SC_BATT:
            return c == C_BATTERY && !is_hot_load(t);
        case SC_NONCORE:
            if (c == C_CORE || c == C_SHELL) return 0;
            if (c == C_BATTERY || c == C_BOARD) return 0;
            return 1;
        default:
            return 0;
    }
}

/* core 无候选时的兜底：与 _sd_spoof_fallback_ok 一致 */
int fallback_ok(const char *t)
{
    if (is_not_temp(t)) return 0;
    int c = cls_of(t);
    if (c == C_BATTERY || c == C_BOARD || c == C_SHELL) return 0;
    if (is_hot_load(t)) return 0;
    return 1;
}

/* 温度归一：>=2000 毫度、>=150 十分之一度、其余摄氏度；负数与 >150 视为无效 */
int temp_norm(const char *s)
{
    char t[32];
    size_t i = 0;
    if (!s || !*s) return -1000;
    while (s[i] && i < sizeof t - 1) { t[i] = s[i]; i++; }
    t[i] = 0;
    char *dot = strchr(t, '.');
    if (dot) *dot = 0;
    if (!t[0]) return -1000;
    for (char *p = t; *p; p++)
        if (*p < '0' || *p > '9') return -1000;
    long v = atol(t);
    if (v >= 2000) v /= 1000;
    else if (v >= 150) v /= 10;
    if (v > 150) return -1000;
    return (int)v;
}

int zone_temp(const zone_t *z)
{
    char b[MAXPATH + 8], v[64];
    snprintf(b, sizeof b, "%s/temp", z->path);
    if (read_line(b, v, sizeof v) < 0) return -1000;
    return temp_norm(v);
}

/* 写伪装时按当前读数推断单位，与 sd_zone_temp_unit 一致 */
int zone_unit(const char *zp)
{
    char b[MAXPATH + 8], v[64];
    snprintf(b, sizeof b, "%s/temp", zp);
    if (read_line(b, v, sizeof v) < 0) return 0;   /* 毫度 */
    char *dot = strchr(v, '.');
    if (dot) *dot = 0;
    long n = atol(v);
    if (n >= 2000) return 0;
    if (n >= 150) return 1;
    return 2;
}

void zones_scan(void)
{
    g_zn = 0;
    g_temp_fail = 0;
    DIR *d = opendir(g_therm);
    if (!d) { g_scanned = 1; return; }
    struct dirent *de;
    while ((de = readdir(d)) && g_zn < MAXZ) {
        if (strncmp(de->d_name, g_zone_pref, strlen(g_zone_pref))) continue;
        zone_t *z = &g_z[g_zn];
        snprintf(z->path, sizeof z->path, "%s/%s", g_therm, de->d_name);
        char tp[MAXPATH + 8];
        snprintf(tp, sizeof tp, "%s/type", z->path);
        if (read_line(tp, z->type, sizeof z->type) < 0) continue;
        z->cls = cls_of(z->type);
        g_zn++;
    }
    closedir(d);
    g_scanned = 1;
    g_spoof_force = 1;   /* 重扫后节点可能变了，伪装必须重做一遍 */
    log_msg("D", "scan", "温区 %d 个", g_zn);
}

/* ------------------------------------------------------------------ 伪装 */

char g_spoof_dir[MAXPATH] = "/dev/qc";

/* 确保伪装落点可用；返回实际目录 */
const char *spoof_dir(void)
{
    const char *env = getenv("SD_SPOOF_DIR");
    if (env && *env) {
        mkdir_p(env);
        chmod(env, 0700);
        if (access(env, W_OK) == 0) return env;
    }
    mkdir_p(g_spoof_dir);
    chmod(g_spoof_dir, 0700);
    if (access(g_spoof_dir, W_OK) == 0) return g_spoof_dir;
    return g_run;
}

int spoof_one(zone_t *z, int celsius)
{
    int unit = zone_unit(z->path);
    int ms = unit == 1 ? celsius * 10 : (unit == 2 ? celsius : celsius * 1000);

    char target[MAXPATH + 8];
    snprintf(target, sizeof target, "%s/temp", z->path);
    umount2(target, MNT_DETACH);

    const char *base = strrchr(z->path, '/');
    base = base ? base + 1 : z->path;
    const char *sd = spoof_dir();

    char tf[MAXPATH + 64], body[24];
    snprintf(body, sizeof body, "%d\n", ms);
    snprintf(tf, sizeof tf, "%s/%s.temp", sd, base);
    if (write_str(tf, body) < 0) {
        snprintf(tf, sizeof tf, "%s/%s.temp", g_run, base);
        if (write_str(tf, body) < 0) return -1;
    }
    chmod(tf, 0644);
    if (mount(tf, target, NULL, MS_BIND, NULL) < 0) return -1;
    return 0;
}

/* core 分类完全没命中时（部分机型的 type 名不规范），放宽到"非电池/非板级/非壳温" */
int scope_fallback(int scope, int sent)
{
    if (scope != SC_CORE) return 0;
    for (int i = 0; i < g_zn; i++) {
        if (i == sent) continue;
        if (in_scope(g_z[i].type, SC_CORE)) return 0;
    }
    return 1;
}

/* 作用域内是否全已达到目标值（稳态下就不用反复 umount/mount） */
int spoof_satisfied(int scope, int celsius, int *total)
{
    int ok = 0, need = 0, sent = -1;
    pick_sentinel(&sent, NULL);
    int fallback = scope_fallback(scope, sent);
    for (int i = 0; i < g_zn; i++) {
        zone_t *z = &g_z[i];
        if (scope != SC_BATT && i == sent) continue;
        int in = in_scope(z->type, scope);
        if (!in && fallback && fallback_ok(z->type)) in = 1;
        if (!in) continue;
        int t = zone_temp(z);
        if (t < -100) continue;
        need++;
        if (t == celsius) ok++;
    }
    if (total) *total = need;
    return need > 0 && ok == need;
}

int spoof_apply(int scope, int celsius, int quiet)
{
    if (celsius < 20 || celsius > 100) {
        log_msg("E", "thermal", "伪温度超出合理范围(20-100℃): %d", celsius);
        return -1;
    }
    if (scope == SC_BATT && celsius > 45) {
        log_msg("E", "thermal", "电池伪装上限 45℃: %d", celsius);
        return -1;
    }
    if (g_zn == 0) zones_scan();

    int total = 0;
    if (!g_spoof_force && g_spoof_ok[scope] && g_spoof_val[scope] == celsius &&
        spoof_satisfied(scope, celsius, &total)) {
        return 0;
    }

    int prev = g_spoof_val[scope] ? g_spoof_val[scope] : -1;
    int sent = -1;
    pick_sentinel(&sent, NULL);
    int fallback = scope_fallback(scope, sent);

    int hit = 0, fail = 0;
    for (int i = 0; i < g_zn; i++) {
        zone_t *z = &g_z[i];
        if (scope != SC_BATT && i == sent) continue;
        int in = in_scope(z->type, scope);
        if (!in && fallback && fallback_ok(z->type)) in = 1;
        if (!in) continue;
        int t = zone_temp(z);
        if (t < -100) continue;
        if (t == celsius) { hit++; continue; }
        if (spoof_one(z, celsius) == 0) hit++;
        else fail++;
    }

    const char *sn = scope == SC_CORE ? "core" : (scope == SC_NONCORE ? "noncore" : "batt");
    if (hit > 0) {
        g_spoof_val[scope] = celsius;
        g_spoof_ok[scope] = 1;
        /* 只有目标值变了才打日志，否则每轮刷屏 */
        if (!quiet || prev != celsius)
            log_msg("I", "thermal", "伪装 %s → %d℃，命中 %d，失败 %d", sn, celsius, hit, fail);
    } else {
        g_spoof_ok[scope] = 0;
        g_spoof_val[scope] = celsius;   /* 记住这次尝试，下一轮同值不再重复告警 */
        if (prev != celsius)
            log_msg("W", "thermal", "伪装 %s → %d℃ 未命中任何节点（失败 %d）", sn, celsius, fail);
    }
    g_spoof_force = 0;
    return hit > 0 ? 0 : -1;
}

void spoof_clear(void)
{
    for (int i = 0; i < g_zn; i++) {
        char p[MAXPATH + 8];
        snprintf(p, sizeof p, "%s/temp", g_z[i].path);
        umount2(p, MNT_DETACH);
    }
    for (int s = 0; s < 5; s++) { g_spoof_ok[s] = 0; g_spoof_val[s] = 0; }
}

void spoof_clear_scope(int scope)
{
    int n = 0;
    for (int i = 0; i < g_zn; i++) {
        if (!in_scope(g_z[i].type, scope)) continue;
        char p[MAXPATH + 8];
        snprintf(p, sizeof p, "%s/temp", g_z[i].path);
        if (umount2(p, MNT_DETACH) == 0) n++;
    }
    g_spoof_ok[scope] = 0;
    if (n > 0) log_msg("D", "thermal", "撤销作用域 %d 伪装，解除 %d 个节点", scope, n);
}

/* ------------------------------------------------------------------ 壳温模拟 */

/* 与 sd_shell_emul 一致：写 shell 类节点的 emul_temp，再补 /proc/shell-temp */
int g_emul_last = -1;

void shell_emul_reset(void) { g_emul_last = -1; }

/* /proc/shell-temp 的格式：idx（0 1234）/ name（shell_front:1234）/ plain（1234）。
 * 三种都是真机见过的；写错格式等于没写，而外壳只看「写成功」会报假绿。
 * 探测一次后缓存；文件不存在时保留 -1，下次再试。 */
int g_shell_fmt = -1;
void shell_fmt_detect(void)
{
    if (g_shell_fmt >= 0) return;
    FILE *f = fopen(g_shellproc, "r");
    if (!f) return;
    char b[128] = "";
    if (!fgets(b, sizeof b, f)) { fclose(f); g_shell_fmt = 0; return; }
    fclose(f);
    if (strchr(b, ':')) { g_shell_fmt = 1; return; }
    char *p = b;
    while (*p && !isdigit((unsigned char)*p)) p++;
    char *q = p;
    while (isdigit((unsigned char)*q)) q++;
    if (q > p && *q && isspace((unsigned char)*q)) g_shell_fmt = 0;
    else if (q > p) g_shell_fmt = 2;
    else g_shell_fmt = 0;
}

void shell_emul(int celsius)
{
    if (celsius == g_emul_last) return;
    g_emul_last = celsius;

    int ms = celsius * 1000, n = 0, ps = 0;
    for (int i = 0; i < g_zn; i++) {
        if (g_z[i].cls != C_SHELL) continue;
        char p[MAXPATH + 16];
        snprintf(p, sizeof p, "%s/emul_temp", g_z[i].path);
        if (access(p, W_OK) != 0) continue;
        char b[24];
        snprintf(b, sizeof b, "%d\n", ms);
        if (write_str(p, b) == 0) n++;
    }
    /* 与 sd_shell_emul 一致：/proc/shell-temp 没有「写 0 = 关闭模拟」的语义，
     * 写 0 会被读成 0℃，插电头几秒进低温保护（锁 5V/500mA）。关闭时干脆不写，
     * 交还驱动自己更新；写死 30℃ 又会让节点永久停在假值。 */
    if (celsius != 0 && access(g_shellproc, W_OK) == 0) {
        shell_fmt_detect();
        char b[256];
        size_t o = 0;
        if (g_shell_fmt == 1) {
            snprintf(b, sizeof b, "shell_front:%d\nshell_frame:%d\nshell_back:%d\n",
                     ms, ms, ms);
        } else if (g_shell_fmt == 2) {
            snprintf(b, sizeof b, "%d\n", ms);
        } else {
            /* 一次写完：逐条重定向到普通文件时后一条会截断前一条，只剩最后一行 */
            for (int t = 0; t <= 9; t++)
                o += snprintf(b + o, sizeof b - o, "%d %d\n", t, ms);
        }
        if (write_str(g_shellproc, b) == 0) ps = 1;
    }

    if (celsius == 0) g_emul_ok = 1;
    else if (n > 0 || ps > 0) {
        g_emul_ok = 1;
        /* 写进去不等于生效：回读一次壳温，差超过 2℃ 说明被别的写者盖掉或
         * 节点没接受。只记 D 级，不改 g_emul_ok —— 有的机型 temp 更新有延迟，
         * 拿它当失败判据会误报「写入失败」。 */
        int mx = -1000;
        for (int i = 0; i < g_zn; i++) {
            if (g_z[i].cls != C_SHELL) continue;
            int t = zone_temp(&g_z[i]);
            if (t > mx) mx = t;
        }
        if (mx > -100) {
            int d = mx - celsius;
            if (d < 0) d = -d;
            if (d > 2)
                log_msg("D", "thermal", "壳温回读 %d℃ 与目标 %d℃ 差 %d℃，模拟可能没生效",
                        mx, celsius, d);
        }
    } else {
        g_emul_ok = 0;
        log_msg("W", "thermal", "壳温节点不可写（无 emul_temp 或权限被拒），目标 %d℃", celsius);
    }
}

/* ------------------------------------------------------------------ 电池伪装 */

void batt_sp_off(void)
{
    spoof_clear_scope(SC_BATT);
    g_batt_sp_on = 0;
    g_batt_sp_last = 0;
}

/* 电池温区伪装的上限：目标 = min(shell_temp, MAX)。
 * 真实温度到 batt_stop 就撤销（默认 40℃，0 可关）。 */
#define BATT_SPOOF_MAX 34

void batt_sp_guard(void)
{
    /* charge 模式由 charge_batt_spoof 自己管电池温区，这里再插一手会把
     * 它写的目标覆盖成手动值。 */
    if (!strcmp(g_c.temp_mode, "charge")) return;

    int want = g_c.batt_spoof;
    if (want <= 0) {
        if (g_batt_sp_on) batt_sp_off();
        return;
    }
    if (want < 20 || want > 45) { batt_sp_off(); return; }
    if (!strcmp(g_c.temp_mode, "off")) { batt_sp_off(); return; }

    /* 真实温度到线就撤销：伪装压低温度会让系统不降流，最后由硬件保护拉闸，
     * 功率掉到 30-40W 且不自己恢复。实测 RMX5200 41℃ 时 38W，撤掉后 50-65W。
     * g_c.batt_stop = 0 关闭，默认 40。 */
    if (g_c.batt_stop > 0) {
        int real = batt_temp_ps();
        if (real >= 0 && real >= g_c.batt_stop) {
            if (g_batt_sp_on) {
                batt_sp_off();
                log_msg("W", "thermal",
                        "电池真实 %d℃ ≥ %d℃，撤销电池温区伪装（交还原厂，避免硬件拉闸）",
                        real, g_c.batt_stop);
            }
            return;
        }
    }

    if (want == g_batt_sp_last && g_batt_sp_on) return;
    if (spoof_apply(SC_BATT, want, 1) == 0) {
        g_batt_sp_last = want;
        g_batt_sp_on = 1;
    }
}

/* 充电时的电池温区：压到 min(壳温目标, 34)。
 * cool_down 的触发源是电池温区，驱动只在屏幕状态变化时重算档位；电池看起来
 * 一直是 44℃，亮屏那一下必然被压。这里压住源头，比事后写 cool_down 更省事。
 * 真实温度到 batt_stop 就撤销（与 batt_sp_guard 一致）。 */
void charge_batt_spoof(int shell_out)
{
    int real = batt_temp_ps();

    if (real < 0) {
        if (g_batt_sp_on) batt_sp_off();
        return;
    }
    int tgt = shell_out < BATT_SPOOF_MAX ? shell_out : BATT_SPOOF_MAX;
    if (tgt < 20) tgt = 20;

    /* 真实温度到线就撤销：伪装压低温度会让系统不降流，最后由硬件保护拉闸，
     * 功率掉到 30-40W 且不自己恢复。实测 RMX5200 41℃ 时 38W，撤掉后 50-65W。
     * g_c.batt_stop = 0 关闭，默认 40。 */
    if (g_c.batt_stop > 0 && real >= g_c.batt_stop) {
        if (g_batt_sp_on) {
            batt_sp_off();
            log_msg("W", "thermal",
                    "电池真实 %d℃ ≥ %d℃，撤销电池温区伪装（交还原厂，避免硬件拉闸）",
                    real, g_c.batt_stop);
        }
        return;
    }

    /* 本来就比目标凉：不压，也别把值往上写（那会变成加热） */
    if (real <= tgt) {
        if (g_batt_sp_on) batt_sp_off();
        return;
    }
    if (g_batt_sp_on && tgt == g_batt_sp_last) return;

    if (spoof_apply(SC_BATT, tgt, 1) == 0) {
        g_batt_sp_last = tgt;
        g_batt_sp_on = 1;
        log_msg("I", "charge", "电池温区伪装 %d℃ → %d℃（cool_down 的触发源）",
                real, tgt);
    }
}

/* ------------------------------------------------------------------ 壳温目标 */

/* 与 sd_shell_target 一致：把壳温上报压到屏障下方，留 gap 并随余量爬升 */
int shell_target(void)
{
    int base = g_c.shell_temp;

    g_tl_out[0] = 0;
    g_tl_real[0] = 0;
    g_tl_lim[0] = 0;
    g_tl_zone[0] = 0;

    /* 真实读数只用于遥测与日志，不再参与决策 */
    int cur = -1000;
    int bz = -1;
    if (pick_batt_zone(&bz) == 0) {
        const char *nm = strrchr(g_z[bz].path, '/');
        snprintf(g_tl_zone, sizeof g_tl_zone, "%s", nm ? nm + 1 : g_z[bz].path);
        /* 电池伪装开着时要读电量计，否则拿到的是自己写的假值 */
        if (sentinel_temp(bz, &cur) < 0) cur = -1000;
        if (g_batt_ps || batt_spoof_on()) snprintf(g_tl_zone, sizeof g_tl_zone, "battery(ps)");
    } else {
        int v = batt_temp_ps();
        if (v > -100) {
            cur = v;
            snprintf(g_tl_zone, sizeof g_tl_zone, "battery(ps)");
        } else {
            int si = -1, sc = 0;
            if (pick_sentinel(&si, &sc) == 0) {
                const char *nm = strrchr(g_z[si].path, '/');
                snprintf(g_tl_zone, sizeof g_tl_zone, "%s", nm ? nm + 1 : g_z[si].path);
                if (sentinel_temp(si, &cur) < 0) cur = -1000;
            }
        }
    }
    if (cur > -100) {
        g_temp_fail = 0;
        snprintf(g_tl_real, sizeof g_tl_real, "%d", cur);
    } else {
        g_temp_fail++;
    }

    /* 极速模式：恒定伪装，不看真实温度、不设温度墙。
     * 下限 20℃：再低不少平台判 NTC 开路，反而锁 5V/500mA，比不伪装更慢。 */
    if (base < 20) base = 20;
    if (base > 33) base = 33;
    snprintf(g_tl_out, sizeof g_tl_out, "%d", base);
    return base;
}

/* 与 sd_charge_tick 一致：只有电芯没到 fast_cap 才接管壳温 */
void charge_tick(void)
{
    char st[32];
    batt_status(st, sizeof st);
    if (strcmp(st, "Charging") && strcmp(st, "Full")) {
        shell_emul(0);
        g_tl_real[0] = g_tl_out[0] = g_tl_lim[0] = g_tl_zone[0] = 0;
        return;
    }
    /* 不设电量阈值：插着电就一直伪装，充到 100% 也不再交还 */
    int out = shell_target();
    shell_emul(out);
    charge_batt_spoof(out);
}

