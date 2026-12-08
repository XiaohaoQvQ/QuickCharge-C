#include "qcmon.h"

/* ------------------------------------------------------------- 面板数据 */

const char *module_state(const char **why)
{
    if (daemon_pid() > 0) { *why = ""; return "ok"; }
    char p[MAXPATH + 32];
    snprintf(p, sizeof p, "%s/need_reboot", g_data);
    if (f_exists(p)) { *why = "刚安装，等重启"; return "reboot"; }
    *why = "守护未运行";
    return "down";
}

long sensor_age(void)
{
    char b[320];
    if (read_line(g_sensor, b, sizeof b) < 0) return -1;
    long up = strtol(b, NULL, 10);
    long a = up_ticks() - up;
    return a >= 0 ? a : -1;
}

void json_str(const char *s)
{
    putchar('"');
    for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
        if (*p == '"' || *p == '\\') { putchar('\\'); putchar(*p); }
        else if (*p == '\n') fputs("\\n", stdout);
        else if (*p < 0x20) putchar(' ');
        else putchar(*p);
    }
    putchar('"');
}

int app_json(void)
{
    char zone[64] = "none", core[16] = "off", nc[16] = "off";
    char hznow[24] = "off", hzstate[24] = "off";
    const char *src = "";
    int real = -1000;

    zones_scan();
    screen_tick();
    screen_tick();
    real_temp(&real, zone, sizeof zone, &src);

    if (g_c.core_temp >= 20) snprintf(core, sizeof core, "%d", g_c.core_temp);
    if (g_c.noncore_temp >= 20) snprintf(nc, sizeof nc, "%d", g_c.noncore_temp);

    const char *mode = g_c.temp_mode;
    if (!strcmp(mode, "dyn")) mode = "static";

    /* 上报值：静态模式按设置值；仅充电模式插电才算 */
    int target = 0;
    char st[24] = "";
    batt_status(st, sizeof st);
    int chg = !strcmp(st, "Charging") || !strcmp(st, "Full");
    if (!strcmp(mode, "static") || (!strcmp(mode, "charge") && chg)) {
        if (shell_target() >= 20) target = atoi(g_tl_out);
    }
    int shv = g_c.shell_temp;
    if (target > 0) shv = target;

    /* 刷新率 */
    int hz = hz_want();
    if (hz) {
        int peak = -1, mn = -1;
        hz_read_pair(&peak, &mn);
        snprintf(hznow, sizeof hznow, "%d", peak > 0 ? peak : 0);
        if (peak != hz || mn != hz) snprintf(hzstate, sizeof hzstate, "drift");
        else if (hz_lowpower()) snprintf(hzstate, sizeof hzstate, "low_power");
        else snprintf(hzstate, sizeof hzstate, "ok");
    }

    char ver[32] = "";
    if (prop_key("version", ver, sizeof ver) < 0) snprintf(ver, sizeof ver, "%s", VER);

    char nm_list[MAXPATH + 32], mmn[64] = "";
    const char *mmode = mount_mode(nm_list, sizeof nm_list);
    long nmn = f_exists(nm_list) ? count_lines(nm_list) : 0;
    if (strstr(mmode, "meta") && mm_dir()) snprintf(mmn, sizeof mmn, "%s", mm_name());

    char hzlist[128] = "60 90 120 144 165 185";
    {
        char p[MAXPATH + 32];
        snprintf(p, sizeof p, "%s/hz.list", g_run);
        long z = f_size(p);
        if (z > 0 && z < (long)sizeof hzlist) {
            FILE *f = fopen(p, "r");
            if (f) {
                size_t r = fread(hzlist, 1, sizeof hzlist - 1, f);
                hzlist[r] = 0;
                fclose(f);
                for (char *q = hzlist; *q; q++) if (*q == '\n' || *q == '\r') *q = ' ';
            }
        }
    }

    long dp = daemon_pid();
    long dage = hb_age();
    char bc_p[MAXPATH + 32];
    snprintf(bc_p, sizeof bc_p, "%s/boot.count", g_data);
    long bc = f_num(bc_p, 0);

    proto_resolve();
    long ufma = 0;
    int ufmv = 0;
    {
        char p[16] = "";
        FILE *f = fopen(g_uf_state_f, "r");
        if (f) {
            if (fscanf(f, "%15s %ld %d", p, &ufma, &ufmv) < 1) { ufma = 0; ufmv = 0; }
            fclose(f);
        }
    }

    const char *why = "";
    const char *mst = module_state(&why);

    printf("{\"version\":"); json_str(ver);
    printf(",\"mode\":"); json_str(mode);
    printf(",\"shell_temp\":%d,\"shell_set\":%d,\"target\":%d", shv, g_c.shell_temp, target);
    printf(",\"core\":\"%s\",\"noncore\":\"%s\",\"level\":\"%d\"", core, nc, g_c.log_level);
    printf(",\"sentinel\":"); json_str(zone);
    if (real > -100) printf(",\"real\":%d", real);
    else             printf(",\"real\":null");
    printf(",\"real_src\":"); json_str(src);
    printf(",\"real_age\":%ld", src && !strcmp(src, "cache") ? sensor_age() : -1);
    printf(",\"real_why\":\"\",\"emul_ok\":%d", g_emul_ok);
    printf(",\"screen\":%d,\"screen_mode\":", g_screen_on ? 1 : 0);
    json_str(scr_state());
    printf(",\"screen_base\":%ld", f_num(g_fcc_norm, 0));
    if (g_c.batt_spoof > 0) printf(",\"batt_spoof\":\"%d\"", g_c.batt_spoof);
    else                    printf(",\"batt_spoof\":\"off\"");
    printf(",\"batt_real\":");
    {
        int bt = batt_temp_ps();
        if (bt > -100) printf("%d", bt); else printf("null");
    }
    printf(",\"unlock\":%s", g_c.chg_unlock ? "true" : "false");
    printf(",\"proto\":"); json_str(g_proto[0] ? g_proto : "unknown");
    printf(",\"uf\":%s", access(g_uf_lease, F_OK) == 0 ? "\"on\"" : "\"off\"");
    printf(",\"uf_auto\":%d,\"uf_ma\":%ld,\"uf_mv\":%d,\"uf_t\":%d,\"uf_tgt\":%d",
           g_c.ufcs_auto, ufma, ufmv, g_c.ufcs_t, g_c.ufcs_mv);
    printf(",\"log_level\":%d,\"tick\":%d,\"mounted\":%d", g_c.log_level, g_c.tick, mounts_count());
    printf(",\"daemon\":%s,\"daemon_age\":%ld,\"boot_count\":%ld,\"safety\":%s",
           dp > 0 ? "true" : "false", dage, bc, bc > 3 ? "true" : "false");
    printf(",\"hz\":\"%s\",\"hz_now\":%s,\"hz_hard\":%d,\"hz_state\":\"%s\",\"hz_list\":",
           hz ? g_c.hz : "off", hz ? hznow : "0", g_c.hz_hard, hzstate);
    json_str(hzlist);
    printf(",\"charging\":%s,\"zones\":%d", chg ? "true" : "false", g_zn);
    printf(",\"mount_mode\":"); json_str(mmode);
    printf(",\"mm_name\":"); json_str(mmn);
    printf(",\"nm_files\":%ld", nmn);
    printf(",\"module_state\":"); json_str(mst);
    printf(",\"module_why\":"); json_str(why);
    printf("}\n");
    return 0;
}

int app_power(void)
{
    zones_scan();
    screen_tick();
    screen_tick();

    char st[32] = "Unknown";
    batt_status(st, sizeof st);
    int chg = !strcmp(st, "Charging") || !strcmp(st, "Full");

    long cap = -1, vbat = -1;
    ps_num("capacity", &cap);
    ps_num("voltage_now", &vbat);
    vbat = uv_norm(vbat);

    long ibat = chg_current();
    long ma = 0;
    const char *src = "ps";
    int cells = cells_count();

    long bma = bcc_current();
    if (bma != 0 && (bma < 0 ? -bma : bma) >= 50) {
        ma = bma;
        src = "bcc";
    } else if (ibat != 0) {
        ma = ibat / 1000;
    }

    /* 电流符号跟状态对齐：充电为正，其余为负 */
    if (ma) {
        if (chg && ma < 0) ma = -ma;
        else if (!chg && ma > 0 && strstr(st, "Discharging")) ma = -ma;
    }
    long scale = 100;
    {
        char v[16];
        if (conf_key("power_scale", v, sizeof v) == 0) {
            long s = strtol(v, NULL, 10);
            if (s >= 50 && s <= 200) scale = s;
        }
    }
    long ma_raw = ma;
    if (scale != 100 && ma) ma = ma * scale / 100;
    long ma_med = ma ? pw_median(ma, chg ? 1 : 0) : 0;

    int bt = batt_temp_ps();

    /* 电压：voltage_now 归一后是 µV（也有机型直接报 mV），面板要 mV */
    long mv;
    if (vbat >= 300000) mv = vbat / 1000;
    else if (vbat > 0)  mv = vbat;
    else                mv = 0;
    if (mv < 3000 || mv > 12000) {
        char p[MAXPATH + 32];
        long v = -1;
        snprintf(p, sizeof p, "%s/bms/voltage_now", g_ps);
        if (path_num(p, &v) == 0) {
            v = uv_norm(v);
            mv = v >= 300000 ? v / 1000 : v;
        }
    }
    if (mv < 3000 || mv > 12000) mv = 0;

    double w = mv && ma_med ? (double)(ma_med < 0 ? -ma_med : ma_med) * (double)mv / 1000000.0 : 0;
    double wr = mv && ma_raw ? (double)(ma_raw < 0 ? -ma_raw : ma_raw) * (double)mv / 1000000.0 : 0;

    printf("{\"ma\":%ld,\"mv\":%ld,\"w\":%.2f,\"wr\":%.2f,\"status\":",
           ma_med ? ma_med : (ma ? ma : 0), mv, w, wr);
    json_str(st);
    printf(",\"cap\":%ld,\"temp\":", cap >= 0 ? cap : 0);
    if (bt > -100) printf("%d", bt); else printf("null");
    printf(",\"cells\":%d,\"cells_src\":\"%s\",\"src\":\"%s\",\"plat\":\"%s\"}\n",
           cells, g_c.cells_mode == 0 ? "auto" : "manual", src, g_plat[0] ? g_plat : "unknown");
    return 0;
}

/* ------------------------------------------------------------- 诊断输出 */

int app_env(void)
{
    char ver[32] = "";
    if (prop_key("version", ver, sizeof ver) < 0) snprintf(ver, sizeof ver, "%s", VER);
    char ch[16] = "";
    prop_key("channel", ch, sizeof ch);

    zones_scan();
    plat_resolve();
    proto_resolve();

    printf("版本      %s（channel=%s）\n", ver, ch[0] ? ch : "?");
    printf("模块      %s\n", g_moddir[0] ? g_moddir : "(未设置)");
    printf("数据      %s\n", g_data);
    printf("平台      %s  协议 %s  温区 %d 个\n", g_plat[0] ? g_plat : "?", g_proto[0] ? g_proto : "?", g_zn);
    printf("节点      shell-temp=%s  emul=%d  votable=%s\n",
           access(g_shellproc, W_OK) == 0 ? "可写" : "不可写", g_emul_ok, g_votable);
    printf("覆盖层    %s（%ld 个产物，%d 条挂载）\n", g_overrides, ovr_count(), mounts_count());
    printf("守护      %s\n", daemon_pid() > 0 ? "运行中" : "未运行");
    return 0;
}

int app_probe(void)
{
    zones_scan();
    plat_resolve();
    proto_resolve();

    printf("温区自检\n");
    printf("  节点根    %s\n", g_therm);
    int nb = 0, nc2 = 0;
    for (int i = 0; i < g_zn; i++) {
        if (g_z[i].cls == C_BATTERY) nb++;
        else if (g_z[i].cls == C_CORE) nc2++;
    }
    printf("  温区       %d 个（电池 %d · 核心 %d · 其它 %d）\n", g_zn, nb, nc2, g_zn - nb - nc2);

    int bi = -1;
    if (pick_batt_zone(&bi) == 0) {
        const char *b = strrchr(g_z[bi].path, '/');
        printf("  电池温区   %s = %d\n", b ? b + 1 : g_z[bi].path, zone_temp(&g_z[bi]));
    } else {
        printf("  电池温区   未找到（回退 power_supply）\n");
    }
    int v = batt_temp_ps();
    printf("  电量计温度 %s\n", v > -100 ? "可读" : "读不到");
    if (v > -100) printf("  电量计值   %d℃\n", v);

    int si = -1, sc = 0;
    if (pick_sentinel(&si, &sc) == 0) {
        const char *b = strrchr(g_z[si].path, '/');
        printf("  哨兵       %s（cls=%s）\n", b ? b + 1 : g_z[si].path, CLS_NAME[g_z[si].cls]);
    } else {
        printf("  哨兵       无可用温区\n");
    }

    printf("  决策现场   mode=%s 目标=%d 真实=%s emul_ok=%d\n",
           g_c.temp_mode, g_c.shell_temp, g_tl_real[0] ? g_tl_real : "-", g_emul_ok);
    printf("  平台/协议  %s / %s（%s）\n",
           g_plat[0] ? g_plat : "?", g_proto[0] ? g_proto : "?", g_proto_why);
    return 0;
}

int app_diag(int argc, char **argv)
{
    int dur = argc > 2 ? atoi(argv[2]) : 120;
    int iv = argc > 3 ? atoi(argv[3]) : 2;
    if (dur < 1) dur = 120;
    if (iv < 1) iv = 2;

    zones_scan();
    plat_resolve();
    proto_resolve();

    printf("采样 %ds / 每 %ds 一行（Ctrl-C 结束）\n", dur, iv);
    printf("%-6s %-7s %-7s %-6s %-6s %-5s %-5s %s\n",
           "t", "vusb", "vbat", "ibat", "pin", "cool", "vooc", "status");

    int n = dur / iv;
    for (int i = 0; i < n; i++) {
        char line[384];
        chg_line(line, sizeof line, NULL, 0);

        long vusb = -1, vbat = -1;
        char p[MAXPATH + 32];
        snprintf(p, sizeof p, "%s/usb/voltage_now", g_ps);
        path_num(p, &vusb);
        vusb = uv_norm(vusb);
        ps_num("voltage_now", &vbat);
        vbat = uv_norm(vbat);
        long ibat = chg_current();
        long cool = -1, vooc = -1;
        oplus_num("cool_down", &cool);
        oplus_num("voocchg_ing", &vooc);
        double w = (vbat > 0 && ibat != 0) ? (double)(ibat < 0 ? -ibat : ibat) * (double)vbat / 1e6 : 0;

        char st[24] = "";
        batt_status(st, sizeof st);
        printf("%-6d %-7.2f %-7.3f %-6ld %-6.1f %-5ld %-5ld %s\n",
               i * iv, vusb / 1e6, vbat / 1e6, ibat / 1000, w,
               cool, vooc, st);
        fflush(stdout);
        if (i + 1 < n) sleep((unsigned)iv);
    }
    return 0;
}

/* 无终端时明确拒绝，而不是傻等输入 */
int app_menu(void)
{
    if (!isatty(0)) {
        printf("当前环境没有终端，交互菜单不可用。\n");
        printf("请用 WebUI，或 qcmon <命令> 直接设置。\n");
        return 1;
    }
    for (;;) {
        printf("\033[H\033[J");
        printf("Quick Charge (QC)\n────────────────────────\n");
        app_status();
        printf("\n1) 温度模式  2) 核心伪装  3) 其它  0) 退出\n选择: ");
        fflush(stdout);
        char b[16] = "";
        if (!fgets(b, sizeof b, stdin)) { printf("\n"); return 0; }
        int c = atoi(b);
        if (c == 0) { printf("\033[H\033[J"); return 0; }
        if (c == 1) {
            printf("\n1) 关闭  2) 静态 22℃  3) 静态 25℃  4) 静态 28℃  5) 仅充电 30℃  0) 返回\n选择: ");
            fflush(stdout);
            if (fgets(b, sizeof b, stdin)) {
                switch (atoi(b)) {
                    case 1: set_temp("off", NULL); break;
                    case 2: set_temp("static", "22"); break;
                    case 3: set_temp("static", "25"); break;
                    case 4: set_temp("static", "28"); break;
                    case 5: set_temp("charge", "30"); break;
                }
            }
        } else if (c == 2) {
            printf("\n1) 关闭  2) 40℃  3) 45℃  4) 50℃  5) 55℃  6) 60℃  0) 返回\n选择: ");
            fflush(stdout);
            if (fgets(b, sizeof b, stdin)) {
                switch (atoi(b)) {
                    case 1: set_scope(SC_CORE, "off"); break;
                    case 2: set_scope(SC_CORE, "40"); break;
                    case 3: set_scope(SC_CORE, "45"); break;
                    case 4: set_scope(SC_CORE, "50"); break;
                    case 5: set_scope(SC_CORE, "55"); break;
                    case 6: set_scope(SC_CORE, "60"); break;
                }
            }
        } else if (c == 3) {
            printf("\n1) 诊断日志：开启  2) 诊断日志：关闭  3) 看错误日志  4) 看开机日志  0) 返回\n选择: ");
            fflush(stdout);
            if (fgets(b, sizeof b, stdin)) {
                int k = atoi(b);
                if (k == 1) set_level("on");
                else if (k == 2) set_level("off");
                else if (k == 3) { char *av[] = { "log", "e", "40", NULL }; app_log(3, av); }
                else if (k == 4) { char *av[] = { "log", "boot", NULL }; app_log(2, av); }
            }
        }
        printf("\n按回车继续…");
        fflush(stdout);
        if (!fgets(b, sizeof b, stdin)) return 0;
    }
}

/* ------------------------------------------------------------- 充电阶梯 */

int g_tier_hit;
void tier_pair(const char *attr, const char *desc)
{
    char v[64];
    long n = 0;
    if (oplus_num(attr, &n) == 0) {
        snprintf(v, sizeof v, "%ld", n);
        printf("  %-28s %-9s %s\n", attr, v, desc);
        g_tier_hit++;
        return;
    }
    if (ps_num(attr, &n) == 0) {
        snprintf(v, sizeof v, "%ld", n);
        printf("  %-28s %-9s %s\n", attr, v, desc);
        g_tier_hit++;
        return;
    }
    char p[MAXPATH + 64];
    snprintf(p, sizeof p, "%s/%s", g_ps, attr);
    long sz = f_size(p);
    if (sz >= 0) {
        char b[64] = "";
        read_line(p, b, sizeof b);
        printf("  %-28s %-9s %s\n", attr, b[0] ? b : "-", desc);
        g_tier_hit++;
    }
}

int app_tiers(void)
{
    zones_scan();
    proto_resolve();

    printf("充电阶梯诊断（能左右充电电流的节点）\n\n");
    printf("  %-28s %-9s %s\n", "node", "value", "wr");

    g_tier_hit = 0;
    tier_pair("charge_control_limit", "thermal HAL 额外限流，0=未限");
    tier_pair("charge_control_limit_max", "thermal HAL 可写到这个上限");
    tier_pair("thermal_charging", "1=系统温控正在限充");
    tier_pair("step_charging", "阶梯充电开关（部分机型有）");
    tier_pair("constant_charge_current_max", "电池侧 FCC，驱动当前允许值");
    tier_pair("constant_charge_current", "同上（瞬时目标）");
    tier_pair("current_max", "电池侧上限");
    tier_pair("bcc_current", "分电流档（双电芯）");
    tier_pair("chg_current_max", "驱动侧充电电流上限");
    tier_pair("cool_down", "亮屏降流档，0=不降");

    if (!g_tier_hit)
        printf("  （一个都没找到：这台机的限流在驱动内部，没有对外节点）\n");

    char st[24] = "";
    batt_status(st, sizeof st);
    int bt = batt_temp_ps();
    int chg = !strcmp(st, "Charging") || !strcmp(st, "Full");
    if (bt > -100) printf("\n电池 %d℃  协议 %s  状态 %s\n", bt, g_proto[0] ? g_proto : "?", st);
    else           printf("\n电池 ?℃  协议 %s  状态 %s\n", g_proto[0] ? g_proto : "?", st);
    if (!chg) printf("当前没在充电，上面输入侧的数值是待机默认值，不代表协商结果。\n");

    printf("\n判读：\n");
    printf("  阶梯来自两处：系统 thermal HAL 写 charge_control_limit / thermal_charging，\n");
    printf("  以及充电驱动按电池温度自己分档（oplus 的 cool_down）。\n");
    printf("  取消这些限制：unlock on（写入前备份原值；不看电池温度，要还原得手动 unlock off）\n");
    printf("  只想看当前谁在限：保持现状，用 diag 采样对比 unlock 前后。\n");
    return 0;
}

/* ============================================ 阶段入口（四个强制脚本的实体） */
/* Magisk 规定 customize / post-fs-data / service / uninstall 必须是 shell，
 * 四个脚本现在只剩一行 exec；真正的编排全在这里，路径与 shell 版逐字对齐。 */

void raw_log(const char *s)
{
    int fd = open(g_log, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644);
    if (fd < 0) return;
    if (write(fd, s, strlen(s)) < 0) { /* 日志写失败不影响流程 */ }
    close(fd);
}

void log_section(const char *tag, const char *extra)
{
    char t[32], b[512];
    ts_str(t, sizeof t);
    if (extra && *extra)
        snprintf(b, sizeof b, "\n======== %s | %s | pid=%d ========\n  %s\n",
                 t, tag, (int)getpid(), extra);
    else
        snprintf(b, sizeof b, "\n======== %s | %s | pid=%d ========\n",
                 t, tag, (int)getpid());
    raw_log(b);
}

void boot_id(char *out, size_t n)
{
    char p[MAXPATH];
    if (read_line(rp("/proc/sys/kernel/random/boot_id", p, sizeof p), out, n) < 0)
        out[0] = 0;
}

void pfs_path(char *out, size_t n)
{
    snprintf(out, n, "%s/phase.pfs", g_data);
}

void phase_write(const char *step)
{
    char p[MAXPATH + 32], bid[64], b[512];
    pfs_path(p, sizeof p);
    boot_id(bid, sizeof bid);
    snprintf(b, sizeof b, "up=%d boot=%s at=%ld pid=%d step=%s moddir=%s cwd=- argv0=qcmon\n",
             up_ticks(), bid, (long)time(NULL), (int)getpid(),
             step, g_moddir[0] ? g_moddir : "?");
    write_str(p, b);
}

int phase_step(char *out, size_t n)
{
    char p[MAXPATH + 32], b[512];
    pfs_path(p, sizeof p);
    out[0] = 0;
    if (read_line(p, b, sizeof b) < 0) return -1;
    char *s = strstr(b, "step=");
    if (!s) return -1;
    s += 5;
    size_t i = 0;
    while (s[i] && s[i] != ' ' && i + 1 < n) { out[i] = s[i]; i++; }
    out[i] = 0;
    return 0;
}

/* 本次开机写过没有：boot_id 必须一致，up 也不能大于当前开机秒数 */
int phase_fresh(void)
{
    char p[MAXPATH + 32], b[512], bid[64], cid[64];
    pfs_path(p, sizeof p);
    if (read_line(p, b, sizeof b) < 0) return 0;
    char *u = strstr(b, "up=");
    char *k = strstr(b, "boot=");
    if (!u || !k) return 0;
    long up = strtol(u + 3, NULL, 10);
    k += 5;
    size_t i = 0;
    while (k[i] && k[i] != ' ' && i + 1 < sizeof cid) { cid[i] = k[i]; i++; }
    cid[i] = 0;
    boot_id(bid, sizeof bid);
    if (!cid[0] || strcmp(cid, bid)) return 0;
    return up <= up_ticks();
}

void log_up_path(char *out, size_t n)
{
    snprintf(out, n, "%s/log.up", g_data);
}

void log_reset_all(void)
{
    char p[MAXPATH + 32], bid[64], b[128];
    unlink(g_log);
    unlink(g_log_old);
    log_up_path(p, sizeof p);
    boot_id(bid, sizeof bid);
    snprintf(b, sizeof b, "up=%d boot=%s\n", up_ticks(), bid);
    write_str(p, b);
}

int log_is_current(void)
{
    char p[MAXPATH + 32], b[256], bid[64], cid[64];
    if (access(g_log, F_OK) != 0) return 1;
    log_up_path(p, sizeof p);
    if (read_line(p, b, sizeof b) < 0) return 1;
    char *u = strstr(b, "up="), *k = strstr(b, "boot=");
    if (!u || !k) return 1;
    long up = strtol(u + 3, NULL, 10);
    k += 5;
    size_t i = 0;
    while (k[i] && k[i] != ' ' && i + 1 < sizeof cid) { cid[i] = k[i]; i++; }
    cid[i] = 0;
    boot_id(bid, sizeof bid);
    if (cid[0] && strcmp(cid, bid)) return 0;
    return up <= up_ticks() + 5;
}

void stale_clean(void)
{
    char p[MAXPATH + 32], b[32] = "";
    long pid = 0;
    snprintf(p, sizeof p, "%s/daemon.pid", g_run);
    if (read_line(p, b, sizeof b) == 0) pid = strtol(b, NULL, 10);
    if (pid > 1 && pid_alive(pid)) return;
    snprintf(p, sizeof p, "%s/daemon.lock", g_run);
    rm_rf(p);
    snprintf(p, sizeof p, "%s/daemon.pid", g_run);
    unlink(p);
    snprintf(p, sizeof p, "%s/daemon.ver", g_run);
    unlink(p);
    snprintf(p, sizeof p, "%s/launch.pid", g_run);
    unlink(p);
    if (pid > 1) log_msg("I", "boot", "清理上一轮残留的守护锁(旧 pid=%ld)", pid);
}

void conf_del_key(const char *k)
{
    FILE *f = fopen(g_state, "r");
    if (!f) return;
    char out[8192], line[MAXLINE];
    size_t o = 0, kl = strlen(k);
    while (fgets(line, sizeof line, f)) {
        if (!strncmp(line, k, kl) && line[kl] == '=') continue;
        size_t l = strlen(line);
        if (o + l < sizeof out) { memcpy(out + o, line, l); o += l; }
    }
    fclose(f);
    out[o] = 0;
    write_str(g_state, out);
}

/* 守护自身：父进程等它把 pid 写下来，最多 4 秒 */
/* 从 WebUI 拉起的守护还挂在 KSU 给的 cgroup 下：划掉应用时整组被收。
 * setsid() 只换 session、不换 cgroup，所以还是会跟着死（现象就是「守护突然没了，
 * 下次刷新又拉起一个新的」）。这里提高 oom 优先级，并尽量退到上一层 pid 组。
 * 两步都允许失败——写不进去就算了，不能因为脱离失败影响启动。 */
void daemon_detach_env(void)
{
    int fd = open("/proc/self/oom_score_adj", O_WRONLY | O_CLOEXEC);
    if (fd >= 0) { ssize_t w = write(fd, "-1000\n", 6); (void)w; close(fd); }

    FILE *f = fopen("/proc/self/cgroup", "r");
    if (!f) return;
    char line[256], cg[200] = "";
    while (fgets(line, sizeof line, f)) {
        if (strncmp(line, "0::", 3)) continue;
        char *p = line + 3;
        char *e = p + strlen(p);
        while (e > p && (e[-1] == '\n' || e[-1] == '\r')) *--e = 0;
        snprintf(cg, sizeof cg, "%s", p);
        break;
    }
    fclose(f);
    if (!cg[0] || !strcmp(cg, "/")) return;

    char *slash = strrchr(cg, '/');
    if (!slash || slash == cg) return;
    *slash = 0;
    if (!cg[0] || !strcmp(cg, "/sys") || !strcmp(cg, "/system")) return;

    char path[MAXPATH];
    snprintf(path, sizeof path, "/sys/fs/cgroup%s/cgroup.procs", cg);
    fd = open(path, O_WRONLY | O_CLOEXEC);
    if (fd >= 0) {
        char b[32];
        int n = snprintf(b, sizeof b, "%d\n", (int)getpid());
        ssize_t w = write(fd, b, (size_t)n);
        (void)w;
        close(fd);
    }
}

int daemon_launch(void)
{
    const char *nd = getenv("SD_NO_DAEMON");
    if (nd && *nd) return 0;
    if (daemon_pid() > 0) return 1;
    pid_t c = fork();
    if (c < 0) return 0;
    if (c == 0) {
        setsid();
        int fd = open("/dev/null", O_RDWR);
        if (fd >= 0) { dup2(fd, 0); dup2(fd, 1); dup2(fd, 2); if (fd > 2) close(fd); }
        execl("/proc/self/exe", "qcmon", (char *)NULL);
        _exit(127);
    }
    for (int i = 0; i < 40 && daemon_pid() <= 0; i++) usleep(100000);
    return daemon_pid() > 0;
}

int boot_completed(void)
{
    char out[32] = "";
    if (cmd_capture("getprop sys.boot_completed 2>/dev/null", out, sizeof out) < 0) return 0;
    return atoi(out) == 1;
}

