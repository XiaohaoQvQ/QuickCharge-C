#include "qcmon.h"

/* ---------------------------------------------------------------- 环境头 */

void getprop_v(const char *k, char *out, size_t n)
{
    char cmd[128], b[192];
    out[0] = 0;
    snprintf(cmd, sizeof cmd, "getprop %s 2>/dev/null", k);
    FILE *p = popen(cmd, "r");
    if (!p) return;
    if (fgets(b, sizeof b, p)) {
        b[strcspn(b, "\r\n")] = 0;
        snprintf(out, n, "%s", b);
    }
    pclose(p);
}

/* 开启日志时一次性把「判断依据」写清：机型/内核/协议/屏幕/FCC。
 * 以前这些只在 daemon 启动时零散记一点，用户复现完导日志，
 * 还得回头问机型、节点、判定值，来回好几轮。 */
/* 目录下递归数普通文件；打不开返回 -1。 */
int count_tree(const char *dir)
{
    DIR *d = opendir(dir);
    if (!d) return -1;
    int n = 0;
    struct dirent *de;
    char q[MAXPATH];
    while ((de = readdir(d))) {
        struct stat st;
        if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..")) continue;
        snprintf(q, sizeof q, "%s/%s", dir, de->d_name);
        if (lstat(q, &st) != 0) continue;
        if (S_ISDIR(st.st_mode)) {
            int r = count_tree(q);
            if (r > 0) n += r;
        } else if (S_ISREG(st.st_mode)) {
            n++;
        }
    }
    closedir(d);
    return n;
}

/* mountinfo 里 root 字段（第 4 列）以 prefix 开头的挂载条数。 */
int count_mounts_under(const char *prefix)
{
    FILE *f = fopen("/proc/self/mountinfo", "r");
    if (!f) return -1;
    char line[1200];
    int n = 0;
    size_t pl = strlen(prefix);
    while (fgets(line, sizeof line, f)) {
        int col = 0;
        char *save = NULL;
        for (char *t = strtok_r(line, " ", &save); t; t = strtok_r(NULL, " ", &save)) {
            if (++col == 4) {
                if (!strncmp(t, prefix, pl)) n++;
                break;
            }
        }
    }
    fclose(f);
    return n;
}

void log_env(void)
{
    char model[64], rom[64], soc[64], kver[64] = "";
    char type[32] = "", rt[32] = "", p[MAXPATH];
    long vooc = -1, tech = -1, vmax = -1, cmax = -1;
    FILE *f;

    getprop_v("ro.product.model", model, sizeof model);
    getprop_v("ro.build.display.id", rom, sizeof rom);
    getprop_v("ro.soc.model", soc, sizeof soc);
    plat_resolve();
    f = popen("uname -r 2>/dev/null", "r");
    if (f) { if (fgets(kver, sizeof kver, f)) kver[strcspn(kver, "\r\n")] = 0; pclose(f); }

    log_msg("I", "env", "device=%s rom=%s kernel=%s soc=%s(%s) tick=%ds mode=%s",
            model[0] ? model : "?", rom[0] ? rom : "?", kver[0] ? kver : "?",
            soc[0] ? soc : "?", g_plat, g_c.tick, g_c.temp_mode);

    snprintf(p, sizeof p, "%s/usb/type", g_ps);
    if (read_line(p, type, sizeof type) < 0) type[0] = 0;
    type[strcspn(type, "\r\n")] = 0;
    snprintf(p, sizeof p, "%s/usb/real_type", g_ps);
    if (read_line(p, rt, sizeof rt) < 0) rt[0] = 0;
    rt[strcspn(rt, "\r\n")] = 0;
    oplus_num("voocchg_ing", &vooc);
    oplus_num("charge_technology", &tech);
    snprintf(p, sizeof p, "%s/usb/voltage_max", g_ps);
    path_num(p, &vmax);
    snprintf(p, sizeof p, "%s/usb/current_max", g_ps);
    path_num(p, &cmax);
    vmax = uv_norm(vmax);
    cmax = uv_norm(cmax);
    log_msg("I", "env", "usb type=%s real_type=%s vooc=%ld tech=%ld vmax=%ld cmax=%ld",
            type[0] ? type : "?", rt[0] ? rt : "?", vooc, tech, vmax, cmax);

    screen_scan();
    log_msg("I", "env", "screen bl=%s nodes=%d fb=%s 判定=%s",
            g_bl, g_bl_cnt, g_fb, g_screen_on ? "亮" : "灭");

    curr_prepare();
    {
        /* 两个数一起给：只写一个「候选数」会让人以为节点都存在，
         * 只写「存在数」又会把启动早期那个 0 读成永久状态。 */
        int ex = curr_existing();
        if (ex > 0)
            log_msg("I", "env", "charge nodes=%d/%d（存在/候选）", ex, g_curr_n);
        else
            log_msg("W", "env", "charge nodes=0/%d（候选都在、文件还没出现，每轮重新探测）", g_curr_n);
        g_curr_ex = ex;

        /* 到底是哪几个节点在：只给数量时「fcc 节点=none」是一句没法追查的结论。
         * 打全路径（去掉测试用 sysroot 前缀），重名的 battery/current_max 与
         * usb/current_max 才分得开。 */
        if (ex > 0) {
            char hits[400];
            size_t o = 0, sl = strlen(g_sys);
            hits[0] = 0;
            for (int i = 0; i < g_curr_n && o < sizeof hits - 90; i++) {
                if (access(g_curr_nodes[i], F_OK) != 0) continue;
                const char *pp = g_curr_nodes[i];
                if (sl && !strncmp(pp, g_sys, sl)) pp += sl;
                o += snprintf(hits + o, sizeof hits - o, "%s%s", o ? " " : "", pp);
            }
            if (o) log_msg("I", "env", "charge nodes 命中=%s", hits);
        }
    }

    /* cool_down 在不在、读不读得到：只读它，但状态得先记清楚 */
    {
        char cn[MAXPATH];
        if (cool_node(cn, sizeof cn) == 0) {
            int v = 0;
            if (read_int(cn, &v) == 0) log_msg("I", "env", "cool_down=%d（%s）", v, cn);
            else log_msg("W", "env", "cool_down 节点存在但读不到（%s）", cn);
        } else {
            log_msg("I", "env", "cool_down=none（本机没有这个节点，不算失败）");
        }
    }

    /* 覆盖层状态：文件数 / 挂载条数 / 注入方式 / 是否存活。一加 15 那次
     * 「完全不生效」只能靠「有没有那句未生效」反推，因为 env 里没有可对照的数字。
     * nm= 与 shell 版 sd_dump_env 对齐：元模块激活时没有 bind mount，清单记在
     * nm.list 里；这时候还按 ovm>0 判存活会打出 alive=no —— 明明注入成功了，
     * 日志却说没生效，正好是这套字段要避免的那种误导。 */
    {
        char ov[MAXPATH], pre[MAXPATH + 2];
        int ovn = 0, ovm = 0, nm = nm_or_mm_active(), alive;
        if (g_moddir[0]) {
            snprintf(ov, sizeof ov, "%s/files", g_moddir);
            ovn = count_tree(ov); if (ovn < 0) ovn = 0;
            snprintf(pre, sizeof pre, "%s/files/", g_moddir);
            ovm = count_mounts_under(pre); if (ovm < 0) ovm = 0;
        }
        if (nm) {
            /* 与 sd_mounts_alive 的 nm 分支一致：nm.list 非空且 $MODDIR/system 存在 */
            char nl[MAXPATH], nr[MAXPATH];
            struct stat st;
            snprintf(nl, sizeof nl, "%s/nm.list", g_data);
            snprintf(nr, sizeof nr, "%s/system", g_moddir[0] ? g_moddir : "/nonexistent");
            alive = count_lines(nl) > 0 && stat(nr, &st) == 0 && S_ISDIR(st.st_mode);
        } else {
            alive = ovm > 0;
        }
        log_msg("I", "env", "overrides=%d mounts=%d nm=%s alive=%s",
                ovn, ovm, nm ? "nomount" : "bind",
                ovn == 0 ? "-" : (alive ? "yes" : "no"));
    }
}

/* ------------------------------------------------------------------ 协议识别 */

/* 与 sd_proto_resolve 一一对应。判定顺序是踩出来的：MMS 在线位 → tech 私有档 →
 * votable → 类型串 → voocchg_ing → 公有字样 → tech≥14 → 类型串 PD → 协商电压。 */

char g_proto[16] = "";
char g_proto_why[96] = "";
int path_str(const char *p, char *out, size_t n)
{
    if (read_line(p, out, n) < 0) return -1;
    for (char *q = out; *q; q++) if (*q == '\n' || *q == '\r') { *q = 0; break; }
    return out[0] ? 0 : -1;
}

int usb_present(void)
{
    char p[MAXPATH + 64], b[32] = "";
    long v = -1, i = -1;

    snprintf(p, sizeof p, "%s/usb/online", g_ps);
    if (path_str(p, b, sizeof b) < 0) {
        snprintf(p, sizeof p, "%s/usb/present", g_ps);
        b[0] = 0;
        path_str(p, b, sizeof b);
    }
    if (!strcmp(b, "1") || !strcmp(b, "Y") || !strcmp(b, "y") ||
        !strcmp(b, "yes") || !strcmp(b, "true")) return 1;
    if (!strcmp(b, "0") || !strcmp(b, "N") || !strcmp(b, "n") ||
        !strcmp(b, "no") || !strcmp(b, "false")) return 0;

    /* ColorOS 16 上 power_supply/usb 可能只是空壳，实测电压得再看 oplus 节点 */
    snprintf(p, sizeof p, "%s/usb/voltage_now", g_ps);
    if (path_num(p, &v) < 0) {
        snprintf(p, sizeof p, "%s/voltage_now", g_oplus_usb);
        path_num(p, &v);
    }
    v = uv_norm(v);
    i = chg_input();
    if (v >= 4000000 && i >= 100000) return 1;

    char st[32];
    batt_status(st, sizeof st);
    if (strstr(st, "Charging") || strstr(st, "Full")) return 1;
    return 0;
}

/* 单条 MMS 在线位：item_id=0 且 data=1 才算在线；-2 表示本机没这个 topic */
int mms_bit(const char *name)
{
    char p[MAXPATH + 96], b[32];
    snprintf(p, sizeof p, "%s/%s/item_id", g_mms, name);
    if (access(p, F_OK) != 0) return -2;
    if (path_str(p, b, sizeof b) < 0 || strcmp(b, "0")) return -1;
    snprintf(p, sizeof p, "%s/%s/data", g_mms, name);
    if (path_str(p, b, sizeof b) < 0 || strcmp(b, "1")) return -1;
    return 0;
}

int proto_votable(void)
{
    const char *UP[] = { "UFCS", "PPS", NULL };
    char d[MAXPATH + 64], b[MAXPATH + 96];
    const char *hit = NULL;
    for (int u = 0; UP[u]; u++) {
        const char *suf[] = { "_CURR", "", "_curr", NULL };
        for (int s = 0; suf[s]; s++) {
            snprintf(d, sizeof d, "%s/%s%s", g_votable, UP[u], suf[s]);
            snprintf(b, sizeof b, "%s/force_val", d);
            long v;
            if (path_num(b, &v) < 0 || v <= 0) continue;
            long a = 0;
            snprintf(b, sizeof b, "%s/force_active", d);
            path_num(b, &a);
            if (a == 1) {
                snprintf(g_proto, sizeof g_proto, "%s", !strcmp(UP[u], "UFCS") ? "ufcs" : "pps");
                snprintf(g_proto_why, sizeof g_proto_why, "votable:%s%s 已激活", UP[u], suf[s]);
                return 0;
            }
            if (!hit) hit = UP[u];
        }
    }
    if (!hit) return -1;
    snprintf(g_proto, sizeof g_proto, "%s", !strcmp(hit, "UFCS") ? "ufcs" : "pps");
    snprintf(g_proto_why, sizeof g_proto_why, "votable:%s_CURR", hit);
    return 0;
}

void proto_forget(void)
{
    g_proto[0] = 0;
    g_proto_why[0] = 0;
}

void proto_resolve(void)
{
    if (g_proto[0]) return;
    if (!usb_present()) {
        snprintf(g_proto, sizeof g_proto, "none");
        snprintf(g_proto_why, sizeof g_proto_why, "未接适配器");
        return;
    }

    /* MMS 在线位优先：PMS110 上 type 恒 Unknown、tech 拔线后仍是旧值 */
    int seen = 0, on = 0;
    const char *who[] = { "ufcs", "pps", "vooc", "pd", NULL };
    char list[48] = "", first[8] = "";
    for (int i = 0; who[i]; i++) {
        int r = mms_bit(who[i]);
        if (r == -2) continue;
        seen++;
        if (r != 0) continue;
        on++;
        size_t l = strlen(list);
        snprintf(list + l, sizeof list - l, "%s%s", l ? "," : "", who[i]);
        if (!first[0]) snprintf(first, sizeof first, "%s", who[i]);
    }
    if (seen > 0) {
        if (on == 1) {
            snprintf(g_proto, sizeof g_proto, "%s", first);
            snprintf(g_proto_why, sizeof g_proto_why, "mms:%s", first);
            return;
        }
        if (on > 1) {
            snprintf(g_proto, sizeof g_proto, "unknown");
            snprintf(g_proto_why, sizeof g_proto_why, "mms 同时在线 %s", list);
            return;
        }
    }

    char p[MAXPATH + 64], types[160] = "", why[120] = "";
    long tech = -1, vooc = -1;
    snprintf(p, sizeof p, "%s/charge_technology", g_oplus);
    path_num(p, &tech);
    snprintf(p, sizeof p, "%s/voocchg_ing", g_oplus);
    path_num(p, &vooc);

    if (tech >= 1 && tech <= 13) {
        /* 节点存在性用 charge_technology 判，不看 vooc */
        snprintf(p, sizeof p, "%s/charge_technology", g_oplus);
        if (access(p, F_OK) == 0) {
            snprintf(g_proto, sizeof g_proto, "vooc");
            snprintf(g_proto_why, sizeof g_proto_why, "tech=%ld", tech);
            return;
        }
    }

    if (proto_votable() == 0) return;

    const char *REL[] = { "/usb/real_type", "/usb/type", "/battery/charge_type", NULL };
    for (int i = 0; REL[i]; i++) {
        snprintf(p, sizeof p, "%s%s", g_ps, REL[i]);
        if (access(p, F_OK) != 0) continue;
        char t[48];
        if (path_str(p, t, sizeof t) < 0) continue;
        size_t l = strlen(types);
        snprintf(types + l, sizeof types - l, "%s%s", l ? " " : "", t);
        const char *base = strrchr(p, '/');
        l = strlen(why);
        snprintf(why + l, sizeof why - l, "%s%s=%s", l ? " " : "", base ? base + 1 : p, t);
    }
    if (strstr(types, "VOOC") || strstr(types, "vooc") || strstr(types, "SVOOC") ||
        strstr(types, "SuperDart") || strstr(types, "DART") || strstr(types, "Flash") ||
        strstr(types, "SUPERVOOC")) {
        snprintf(g_proto, sizeof g_proto, "vooc");
        snprintf(g_proto_why, sizeof g_proto_why, "%s", why[0] ? why : "type");
        return;
    }
    if (vooc == 1) {
        snprintf(g_proto, sizeof g_proto, "vooc");
        snprintf(g_proto_why, sizeof g_proto_why, "voocchg_ing=1");
        return;
    }
    if (strstr(types, "PPS") || strstr(types, "pps")) {
        snprintf(g_proto, sizeof g_proto, "pps");
        snprintf(g_proto_why, sizeof g_proto_why, "%s", why[0] ? why : "type");
        return;
    }
    if (strstr(types, "UFCS") || strstr(types, "ufcs")) {
        snprintf(g_proto, sizeof g_proto, "ufcs");
        snprintf(g_proto_why, sizeof g_proto_why, "%s", why[0] ? why : "type");
        return;
    }
    /* ColorOS 16 / 真我 UI 7 实测：14=SVOOC、15=UFCS，不是「私有档已退」。
     * PD 的 9V 档最多 3A，跑不出 8.7V×7.8A 的 66W，所以 14 只能是私有档。 */
    if (tech == 14) {
        snprintf(g_proto, sizeof g_proto, "vooc");
        snprintf(g_proto_why, sizeof g_proto_why, "tech=14");
        return;
    }
    if (tech == 15) {
        snprintf(g_proto, sizeof g_proto, "ufcs");
        snprintf(g_proto_why, sizeof g_proto_why, "tech=15");
        return;
    }
    if (tech >= 16) {
        snprintf(g_proto, sizeof g_proto, "pd");
        snprintf(g_proto_why, sizeof g_proto_why, "tech=%ld", tech);
        return;
    }
    if (strstr(types, "PD") || strstr(types, "pd")) {
        snprintf(g_proto, sizeof g_proto, "pd");
        snprintf(g_proto_why, sizeof g_proto_why, "%s", why[0] ? why : "type");
        return;
    }

    long v = 0, c = 0;
    snprintf(p, sizeof p, "%s/usb/voltage_max", g_ps);
    path_num(p, &v);
    snprintf(p, sizeof p, "%s/usb/current_max", g_ps);
    path_num(p, &c);
    if (v >= 8000000 && c >= 5000000) {
        snprintf(g_proto, sizeof g_proto, "vooc");
        snprintf(g_proto_why, sizeof g_proto_why, "协商 %ldV/%ldmA", v / 1000000, c / 1000);
    } else if (v > 5000000) {
        snprintf(g_proto, sizeof g_proto, "unknown");
        snprintf(g_proto_why, sizeof g_proto_why, "协商 %ldV/%ldmA，无协议字样", v / 1000000, c / 1000);
    } else {
        snprintf(g_proto, sizeof g_proto, "unknown");
        snprintf(g_proto_why, sizeof g_proto_why, "普通 USB 口（%ldV/%ldmA）", v / 1000000, c / 1000);
    }
}

