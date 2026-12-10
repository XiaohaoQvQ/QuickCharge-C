#include "qcmon.h"

/* ------------------------------------------------------------------ check */

int count_files(const char *dir)
{
    DIR *d = opendir(dir);
    if (!d) return 0;
    struct dirent *e;
    int n = 0;
    while ((e = readdir(d))) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        char p[MAXPATH * 2];
        snprintf(p, sizeof p, "%s/%s", dir, e->d_name);
        struct stat st;
        if (lstat(p, &st) < 0) continue;
        if (S_ISDIR(st.st_mode)) n += count_files(p);
        else if (S_ISREG(st.st_mode)) n++;
    }
    closedir(d);
    return n;
}

const char *proto_text(void)
{
    if (!strcmp(g_proto, "none")) return "未接适配器";
    if (!strcmp(g_proto, "vooc")) return "VOOC / SuperVOOC 私有快充";
    if (!strcmp(g_proto, "ufcs")) return "UFCS 公有快充";
    if (!strcmp(g_proto, "pps")) return "PPS 公有快充";
    if (!strcmp(g_proto, "pd")) return "PD / 普通快充";
    return "未知";
}

void app_check(void)
{
    char ver[32] = "?", soc[64] = "?", rom[48] = "?";
    prop_key("version", ver, sizeof ver);
    getprop_v("ro.soc.model", soc, sizeof soc);
    getprop_v("ro.build.version.release", rom, sizeof rom);

    printf("== Quick Charge 适配检查 ==\n");
    printf("模块: v%s · %s / Android %s\n", ver, soc[0] ? soc : "?", rom[0] ? rom : "?");

    zones_scan();
    int n = g_zn, ok = 0;
    char emul[MAXPATH] = "";
    for (int i = 0; i < g_zn; i++) {
        if (zone_temp(&g_z[i]) < -100) continue;
        ok++;
        if (!emul[0]) {
            char p[MAXPATH + 16];
            snprintf(p, sizeof p, "%s/emul_temp", g_z[i].path);
            if (access(p, F_OK) == 0) snprintf(emul, sizeof emul, "%s", g_z[i].path);
        }
    }

    char sname[64] = "";
    int zi;
    if (pick_batt_zone(&zi) == 0) {
        const char *b = strrchr(g_z[zi].path, '/');
        snprintf(sname, sizeof sname, "%s", b ? b + 1 : g_z[zi].path);
    }
    int has_shell = access(g_shellproc, F_OK) == 0;

    int cfg = 0;
    {
        char d[MAXPATH];
        if (overrides_dir(d, sizeof d) == 0) cfg = count_files(d);
    }

    curr_prepare();
    int ncur = 0;
    char cur0[MAXPATH] = "";
    for (int i = 0; i < g_curr_n; i++) {
        if (access(g_curr_nodes[i], F_OK) != 0) continue;
        ncur++;
        if (!cur0[0]) snprintf(cur0, sizeof cur0, "%s", g_curr_nodes[i]);
    }

    int cells = cells_count();
    const char *cwhy = "无依据，按单芯";
    if (g_c.cells_mode == 1 || g_c.cells_mode == 2) cwhy = "手动指定";
    else {
        char p[MAXPATH + 64];
        snprintf(p, sizeof p, "%s/aging_ffc_data", g_oplus);
        if (access(p, F_OK) == 0) cwhy = "aging 直报";
        else {
            long v = -1;
            snprintf(p, sizeof p, "%s/battery/voltage_now", g_ps);
            if (path_num(p, &v) < 0) {
                snprintf(p, sizeof p, "%s/voltage_now", g_ps);
                path_num(p, &v);
            }
            v = uv_norm(v);
            if (v >= 6000000 && v <= 9600000) cwhy = "整包电压";
        }
    }

    if (ok == 0) {
        printf("[--] 温区     %d 个 · 一个都读不到\n", n);
        if (g_zn > 0) {
            char b[64] = "";
            char p[MAXPATH + 16];
            snprintf(p, sizeof p, "%s/type", g_z[0].path);
            path_str(p, b, sizeof b);
            printf("     首个温区 %s · type=%s\n", strrchr(g_z[0].path, '/') + 1, b[0] ? b : "?");
        }
    } else {
        printf("[ok] 温区     %d 个 · 可读 %d 个%s%s\n", n, ok,
               sname[0] ? " · 哨兵 " : "", sname);
    }
    if (emul[0]) printf("[ok] 温度改写 emul_temp（%s）\n", strrchr(emul, '/') + 1);
    else if (has_shell) printf("[ok] 温度改写 %s\n", g_shellproc);
    else printf("[--] 温度改写 不可用（无 emul_temp，也无 shell-temp）\n");

    if (cfg > 0) printf("[ok] 配置改写 命中 %d 个\n", cfg);
    else printf("[--] 配置改写 未命中本机型的配置文件\n");

    if (cur0[0]) {
        printf("[ok] 限流     %s\n", cur0);
        if (ncur > 1) printf("             共 %d 个可写节点\n", ncur);
    } else {
        printf("[--] 限流     没找到可写的电流节点\n");
    }

    if (!strcmp(cwhy, "手动指定") || !strcmp(cwhy, "aging 直报"))
        printf("[ok] 电芯     %d 芯 · %s\n", cells, cwhy);
    else
        printf("[--] 电芯     %d 芯 · %s\n", cells, cwhy);

    plat_resolve();
    proto_resolve();
    const char *pt = !strcmp(g_plat, "mtk") ? "MediaTek（MTK）" :
                     !strcmp(g_plat, "qcom") ? "Qualcomm（高通）" : "其他";
    printf("[ok] 平台     %s · %s\n", pt, g_plat[0] ? g_plat : "未知");
    printf("%s 协议     %s（%s）\n",
           (!strcmp(g_proto, "unknown") || !strcmp(g_proto, "none")) ? "[--]" : "[ok]",
           proto_text(), g_proto_why);

    char ufl[96];
    uf_state_write_line(ufl, sizeof ufl);
    if (!strcmp(g_proto, "ufcs") || !strcmp(g_proto, "pps"))
        printf("[ok] 提流     %s（检测到公有快充，自动接管）\n", ufl);
    else
        printf("[--] 提流     %s（仅 UFCS / PPS 生效）\n", ufl);

    /* 输入侧三件套：排功率问题第一眼看这个 */
    long iv = -1, ii = -1, im = -1;
    char p[MAXPATH + 64];
    snprintf(p, sizeof p, "%s/voltage_now", g_oplus_usb);
    if (path_num(p, &iv) < 0) { snprintf(p, sizeof p, "%s/usb/voltage_now", g_ps); path_num(p, &iv); }
    iv = uv_norm(iv);
    snprintf(p, sizeof p, "%s/current_now", g_oplus_usb);
    if (path_num(p, &ii) < 0) { snprintf(p, sizeof p, "%s/usb/current_now", g_ps); path_num(p, &ii); }
    if (ii > 100000 || ii < -100000) ii /= 1000;
    snprintf(p, sizeof p, "%s/usb/current_max", g_ps);
    if (path_num(p, &im) < 0) { snprintf(p, sizeof p, "%s/current_max", g_oplus_usb); path_num(p, &im); }
    if (im > 100000) im /= 1000;

    if (iv > 0) {
        printf("[ok] 输入     %.2fV", (double)iv / 1e6);
        if (ii > 0) printf(" · %.2fA", (double)(ii < 0 ? -ii : ii) / 1000);
        if (im > 0) printf(" · 上限 %.2fA", (double)im / 1000);
        if (iv >= 10000000) printf("（高压档）");
        else if (iv >= 7000000) printf("（9V 档）");
        else if (iv >= 4000000) printf("（5V 档）");
        printf("\n");
    } else {
        printf("[--] 输入     读不到（usb 节点不报电压）\n");
    }

    /* 电芯电流原始值与单位：真机确认量纲就看这一行 */
    const char *CN[] = { "/battery/current_now", "/bms/current_now", NULL };
    for (int i = 0; CN[i]; i++) {
        snprintf(p, sizeof p, "%s%s", g_ps, CN[i]);
        if (access(p, R_OK) != 0) continue;
        long raw;
        if (path_num(p, &raw) < 0) continue;
        int is_ua = raw > 100000 || raw < -100000;
        long nrm = is_ua ? raw / 1000 : raw;
        const char *unit = is_ua ? "µA" : "mA";
        const char *rel = strstr(p, "/class/");
        printf("[ok] 电流     %s 原始 %ld → %ldmA（按 %s）\n",
               rel ? rel + 7 : p, raw, nrm, unit);
        break;
    }

    const char *grade, *note;
    if (ok == 0) { grade = "D"; note = "温区读不到，伪装没有依据"; }
    else if ((emul[0] || has_shell) && cfg > 0) { grade = "A"; note = "全功能可用"; }
    else if (emul[0] || has_shell) { grade = "B"; note = "仅运行时温度改写，本机型配置格式未适配"; }
    else if (cfg > 0) { grade = "C"; note = "仅配置文件改写，内核未开温度模拟"; }
    else { grade = "D"; note = "没有可用的改写路径"; }
    printf("结论: %s（%s）\n", note, grade);

    if (!strcmp(g_plat, "mtk") && !strcmp(g_proto, "vooc"))
        printf("建议: MTK + 私有快充由内核 charger-manager 独立限温；模块不设温度墙，热量交给系统与硬件保护\n");
    else if (!strcmp(g_plat, "mtk"))
        printf("建议: MTK 温度编码与命名都已归一；unlock 不生效时先确认 constant_charge_current_max\n");
}

/* ------------------------------------------------------------------ CLI */

/* 这一组 applet 是 action.sh 的 C 版。迁移期与 shell 并存，输出要与
 * sd_do_status / sd_do_logs 逐字对齐，方便用 diff 做回归。 */

int f_exists(const char *p) { return p && *p && access(p, F_OK) == 0; }

long f_size(const char *p)
{
    struct stat st;
    if (stat(p, &st) < 0) return -1;
    return (long)st.st_size;
}

long f_num(const char *p, long def)
{
    char b[64];
    if (read_line(p, b, sizeof b) < 0) return def;
    char *e = NULL;
    long v = strtol(b, &e, 10);
    if (e == b) return def;
    return v;
}

int pid_alive(long pid) { return pid > 1 && kill((pid_t)pid, 0) == 0; }

/* 模块目录被移走（手动 rm -rf、管理器强删）时守护自己退出。
 * 只看 module.prop：bin/qcmon 在升级瞬间可能短暂缺失，拿它当判据会误退。 */
int mod_present(void)
{
    char p[MAXPATH + 32];
    if (!g_moddir[0] || !f_exists(g_moddir)) return 0;
    snprintf(p, sizeof p, "%s/module.prop", g_moddir);
    return f_exists(p);
}

long daemon_pid(void)
{
    char p[MAXPATH + 32];
    snprintf(p, sizeof p, "%s/daemon.pid", g_run);
    long pid = f_num(p, 0);
    return pid_alive(pid) ? pid : 0;
}

/* 心跳第一列是开机秒数：跨重启后 now-up 为负，按「还没写过心跳」处理 */
long hb_age(void)
{
    char b[64], p[MAXPATH + 32];
    snprintf(p, sizeof p, "%s/hb", g_run);
    FILE *f = fopen(p, "r");
    if (!f) return -1;
    if (!fgets(b, sizeof b, f)) { fclose(f); return -1; }
    fclose(f);
    long up = strtol(b, NULL, 10);
    long age = up_ticks() - up;
    return age >= 0 ? age : -1;
}

int module_dir_ok(const char *d)
{
    char p[MAXPATH + 32];
    if (!f_exists(d)) return 0;
    snprintf(p, sizeof p, "%s/disable", d);
    if (f_exists(p)) return 0;
    snprintf(p, sizeof p, "%s/remove", d);
    if (f_exists(p)) return 0;
    return 1;
}

int nm_active(void)
{
    static const char *N[] = { "meta-nomount", "nomount", NULL };
    char d[MAXPATH];
    for (int i = 0; N[i]; i++) {
        snprintf(d, sizeof d, "%s/modules/%s", g_adb, N[i]);
        if (module_dir_ok(d)) return 1;
    }
    return 0;
}

const char *mm_dir(void)
{
    static const char *M[] = {
        "meta-hybrid_mount", "hybrid_mount", "meta-magic_mount",
        "meta-magic_mount-rs", "meta-mm", "magic_mount", "mountify", NULL
    };
    static char d[MAXPATH];
    for (int i = 0; M[i]; i++) {
        snprintf(d, sizeof d, "%s/modules/%s", g_adb, M[i]);
        if (module_dir_ok(d)) return d;
    }
    return NULL;
}

const char *mm_name(void)
{
    const char *d = mm_dir();
    if (!d) return "";
    const char *b = strrchr(d, '/');
    b = b ? b + 1 : d;
    if (strstr(b, "hybrid")) return "Hybrid Mount";
    if (strstr(b, "mountify")) return "Mountify";
    return "Magic Mount";
}

int overrides_dir(char *out, size_t n)
{
    snprintf(out, n, "%s/files", g_moddir);
    if (f_exists(out)) return 0;
    snprintf(out, n, "%s/overrides", g_data);
    if (f_exists(out)) return 0;
    return -1;
}

/* 与 sd_mounts_alive 同义：mountinfo 里能看到覆盖层，才算真的挂上了 */
int mounts_alive(void)
{
    if (g_c.overrides_off) return 0;
    char d[MAXPATH], line[1024];
    if (overrides_dir(d, sizeof d) < 0) return 0;
    FILE *f = fopen("/proc/self/mountinfo", "r");
    if (!f) return 0;
    int hit = 0;
    while (fgets(line, sizeof line, f)) {
        if (strstr(line, d)) { hit = 1; break; }
    }
    fclose(f);
    return hit;
}

const char *mount_mode(char *nm_list, size_t n)
{
    snprintf(nm_list, n, "%s/nm.list", g_data);
    if (nm_active()) return f_size(nm_list) > 0 ? "nomount" : "nomount-idle";
    if (mm_dir()) return f_size(nm_list) > 0 ? "meta" : "meta-idle";
    if (mounts_alive()) return "bind";
    return "none";
}

/* 与 sd_scr_state 一致；返回静态缓冲，别在一条 printf 里同时调两次 */
const char *scr_state(void)
{
    static char w[32];
    if (!strcmp(g_c.temp_mode, "off")) return "disabled";
    if (f_exists(g_scr_fail)) {
        char node[64];
        if (scr_node(node, sizeof node) == 0 || scr_fcc_node(node, sizeof node) == 0)
            unlink(g_scr_fail);
        else
            return "none";
    }
    if (f_exists(g_scr_way)) {
        if (read_line(g_scr_way, w, sizeof w) >= 0) {
            char *e = w + strlen(w);
            while (e > w && (e[-1] == '\n' || e[-1] == '\r' || e[-1] == ' ')) *--e = 0;
            if (*w) return w;
        }
    }
    return "idle";
}

/* 真实温度：先用守护 330 秒内的遥测缓存，再现场读电池温区 */
void real_temp(int *real, char *zone, size_t zn, const char **src)
{
    char s[320], rs[24], ls[16], zs[64], os[16], ms[16], es[8];
    long up = 0;

    *real = -1000;
    snprintf(zone, zn, "none");
    *src = "未读到";

    if (read_line(g_sensor, s, sizeof s) >= 0 &&
        sscanf(s, "%ld %23s %15s %63s %15s %15s %7s", &up, rs, ls, zs, os, ms, es) == 7) {
        long a = up_ticks() - up;
        if (a >= 0 && a <= 330 && strcmp(rs, "-") && *rs) {
            char *e = NULL;
            long v = strtol(rs, &e, 10);
            if (e != rs) {
                *real = (int)v;
                snprintf(zone, zn, "%s", strcmp(zs, "-") ? zs : "none");
                *src = "cache";
                return;
            }
        }
    }

    int zi;
    if (pick_batt_zone(&zi) == 0) {
        int v;
        if (batt_best(zi, &v) == 0) {
            const char *b = strrchr(g_z[zi].path, '/');
            snprintf(zone, zn, "%s", b ? b + 1 : g_z[zi].path);
            *real = v;
            *src = "live";
        }
    }
}

void app_help(void)
{
    printf("qcmon %s —— Quick Charge 单一入口（C 版）\n\n", VER);
    printf("用法: qcmon <命令> [参数]\n\n");
    printf("  status                    当前状态：模式/伪装/哨兵/接管/配置/守护\n");
    printf("  json                      机器可读状态（JSON，供 WebUI 使用）\n");
    printf("  power                     电流 / 电压 / 功率读数（JSON，供面板采样）\n");
    printf("  check                     适配检查：温区/改写/限流/电芯/平台/协议/输入\n");
    printf("  probe                     温度读取自检（温区/电池节点/决策现场）\n");
    printf("  zones                     温区清单（类型/分类/温度）\n");
    printf("  tiers                     充电阶梯诊断：列出所有能限流的节点与当前值\n");
    printf("  diag [秒] [间隔]          现场诊断采样（默认 120s/2s）\n");
    printf("  env                       环境概要：路径/平台/协议/节点可写性\n\n");
    printf("  temp <off|static|charge> [℃] 温度模式（默认 charge 30℃）\n");
    printf("  shell <℃|off>              等同 temp static\n");
    printf("  base <20-33>               伪装温度（只改数值，不切换模式）\n");
    printf("  core <off|20-100>          CPU/GPU/DDR 固定伪装\n");
    printf("  noncore <off|20-100>       其它温区固定伪装\n");
    printf("  batt <off|20-45>           电池 NTC 伪装（默认关）\n\n");
    printf("  unlock <on|off>            取消充电阶梯限流（写 HAL 限流节点）\n");
    printf("  cool <on|off>              亮屏降流解锁（写 cool_down=0，没效果自动回退）\n");
    printf("  ufcs [on|off|mv N|t N]     UFCS / PPS 自动提流与目标电压/交还温度\n");
    printf("  ovp [on|off|4300-4650]     电压红线：单芯超阈值就撤票交还原厂\n");
    printf("  boost [on|off|2500-12000]  功率助推：在驱动给的 FCC 上逐档加，不涨就回退\n");
    printf("  hz <60-185|off> [soft|hard] 设置刷新率；hard 额外锁定内容帧率匹配\n");
    printf("  hzguard <on|off>           开关强制锁定（档位不变，只切换力度）\n");
    printf("  pscale <50-200>            电流校准百分比\n");
    printf("  cells <auto|1|2>           电芯数：自动判断 / 强制单芯 / 强制双芯\n");
    printf("  level <on|off>             诊断日志开关\n\n");
    printf("  mount | umount             挂载 / 卸载配置覆盖层（umount 连注入一起撤）\n");
    printf("  rebuild                    重新生成并挂载配置覆盖层\n");
    printf("  overrides <on|off>         配置改写总开关\n");
    printf("  cfg                        配置覆盖层状态（产物/镜像/清单/指纹）\n");
    printf("  restart                    重启守护进程（改完参数后强制立即生效）\n");
    printf("  reboot-safe                退出安全模式并立即重挂\n");
    printf("  reset                      恢复初始状态（清空全部参数）\n");
    printf("  get <键> / set <键> <值>    直接读写 state.conf\n");
    printf("  log [e|w|boot|daemon|N]    看日志：级别过滤、段、最后 N 行\n");
    printf("  snap                       写一条充放电快照进日志\n");
    printf("  chg                        充放电快照（单行）\n");
    printf("  sensor                     传感器与屏幕状态快照\n");
    printf("  menu                       交互菜单（仅限有终端的终端模拟器里使用）\n");
    printf("  once / bench [N]           跑一轮决策 / 决策性能测量\n");
    printf("  -v | ver                   版本\n");
    printf("  （无参数）                 启动守护\n");
}

void app_status(void)
{
    char core[16] = "off", nc[16] = "off", bs[16] = "off";
    char zone[64], nm_list[MAXPATH + 32], mode[32];
    char ml[MAXPATH + 32];
    const char *src = "";
    int real = -1000;

    zones_scan();
    /* 守护里靠连续两次读到暗确认息屏；单次命令没有历史，采两次 */
    screen_tick();
    screen_tick();
    real_temp(&real, zone, sizeof zone, &src);

    if (g_c.core_temp >= 20) snprintf(core, sizeof core, "%d", g_c.core_temp);
    if (g_c.noncore_temp >= 20) snprintf(nc, sizeof nc, "%d", g_c.noncore_temp);

    printf("模式      %s", g_c.temp_mode);
    if (!strcmp(g_c.temp_mode, "static"))
        printf(" · 恒定 %d℃", g_c.shell_temp);
    else if (!strcmp(g_c.temp_mode, "charge"))
        printf(" · 恒定 %d℃（插电即写，不设电量阈值）", g_c.shell_temp);
    else
        printf(" · 未启用（仅配置改写生效）");
    printf("\n");

    printf("固定伪装  核心 %s   非核心 %s\n", core, nc);

    if (batt_spoof_on()) {
        int bt = batt_temp_ps();
        snprintf(bs, sizeof bs, "%d", g_c.batt_spoof);
        if (bt > -100) printf("电池伪装  %s℃ · 真实 %d℃\n", bs, bt);
        else           printf("电池伪装  %s℃ · 真实温度读不到\n", bs);
    } else {
        printf("电池伪装  关闭（电池 NTC 真实）\n");
    }

    if (g_c.chg_unlock)
        printf("阶梯解锁  已开启（写 0 解除 HAL 限流，不按温度撤销）\n");
    else
        printf("阶梯解锁  关闭（系统按温度分档；unlock on 可解除）\n");

    if (g_c.cool_unlock) {
        char bad[MAXPATH + 32];
        snprintf(bad, sizeof bad, "%s/cool.bad", g_run);
        if (f_exists(bad))
            printf("降流解锁  已开启 · 本机写着有反噬，本次开机已停手\n");
        else
            printf("降流解锁  已开启（cool_down>0 时写 0，20 秒复查，没效果自动还原）\n");
    } else {
        printf("降流解锁  关闭（亮屏被降流时只记录）\n");
    }

    if (g_c.ovp_guard) {
        int w = g_c.ovp_mv;
        if (w < 4300 || w > 4650) w = OVP_WARN_DEF;
        if (f_exists(g_ovp_hold))
            printf("电压红线  %dmV · 已触发，锁存到拔线（撤票并还原 cool_down）\n", w);
        else
            printf("电压红线  %dmV 连两拍 / 4610mV 单拍（撤票交还原厂，锁存到拔线）\n", w);
    } else {
        printf("电压红线  关闭\n");
    }

    if (g_c.boost) {
        char bt[32] = "";
        if (g_c.boost_ma > 0) {
            printf("功率助推  开启 · 固定 %dmA\n", g_c.boost_ma);
        } else if (read_line(g_boost_tgt, bt, sizeof bt) >= 0 && atoi(bt) > 0) {
            if (f_exists(g_boost_lock))
                printf("功率助推  开启 · 目标 %dmA（本轮已锁定）\n", atoi(bt));
            else
                printf("功率助推  开启 · 目标 %dmA（20 秒一档爬坡中）\n", atoi(bt));
        } else {
            printf("功率助推  开启（插电后自动起步）\n");
        }
    } else {
        printf("功率助推  关闭\n");
    }

    if (real > -100) printf("温度哨兵  %s %d℃  [%s]\n", zone, real, src);
    else             printf("温度哨兵  %s -℃  [%s]\n", zone, src);

    const char *ss = scr_state();
    if (!strcmp(ss, "kernel"))        printf("亮屏快充  已接管（内核 ignore_screen_state）\n");
    else if (!strcmp(ss, "fcc"))      printf("亮屏快充  %s\n", g_screen_on ? "已接管（回写 FCC）" : "息屏交还驱动（下次亮屏再接管）");
    else if (!strcmp(ss, "none"))     printf("亮屏快充  本机不支持（无屏幕状态参数，也没有可写的电池侧电流节点）\n");
    else if (!strcmp(ss, "disabled")) printf("亮屏快充  当前「关闭」模式，不接管\n");
    else {
        long base = f_num(g_fcc_norm, 0);
        if (!g_screen_on)  printf("亮屏快充  已记基准，等待接管\n");
        else if (base > 0) printf("亮屏快充  等待充电（已有基准 %ldmA）\n", base);
        else               printf("亮屏快充  等待充电（还没学到基准，息屏充一次即可）\n");
    }

    snprintf(mode, sizeof mode, "%s", mount_mode(nm_list, sizeof nm_list));
    snprintf(ml, sizeof ml, "%s/mounts.list", g_data);
    long nmn = f_exists(nm_list) ? count_lines(nm_list) : 0;
    int mt = count_uniq(ml);
    if (!strcmp(mode, "nomount"))
        printf("配置      注入 %ld 个文件（NoMount 注入，无挂载）\n", nmn);
    else if (!strcmp(mode, "nomount-idle"))
        printf("配置      NoMount 在位，但没有注入文件（产物未生成或 nm.list 为空，执行 rebuild）\n");
    else if (!strcmp(mode, "meta"))
        printf("配置      %ld 个文件（%s 托管，开机挂载）\n", nmn, mm_name());
    else if (!strcmp(mode, "meta-idle"))
        printf("配置      %s 在位，但没有交付文件\n", mm_name());
    else if (!strcmp(mode, "bind"))
        printf("配置      挂载 %d 个文件\n", mt);
    else if (mt > 0)
        printf("配置      %d 条记录，一条也没挂上\n", mt);
    else
        printf("配置      无需覆盖系统文件\n");

    long dp = daemon_pid();
    long age = hb_age();
    if (dp > 0) {
        if (age >= 0) printf("守护      运行中 pid=%ld（%ld 秒前心跳）\n", dp, age);
        else          printf("守护      运行中 pid=%ld（尚未写心跳）\n", dp);
    } else {
        printf("守护      未运行\n");
    }

    {
        char p[MAXPATH + 32];
        snprintf(p, sizeof p, "%s/boot.count", g_data);
        long bc = f_num(p, 0);
        if (bc > 3) printf("⚠ 安全模式：连续 %ld 次开机未完成，本次未挂载配置\n", bc);
    }
    printf("诊断日志  %s\n", g_c.log_level == 0 ? "关闭" : "开启（详细）");
}

/* 读 state.conf 里某个键的原始值；没有就返回 -1 */
int conf_key(const char *k, char *out, size_t n)
{
    FILE *f = fopen(g_state, "r");
    if (!f) return -1;
    char line[MAXLINE];
    size_t kl = strlen(k);
    int found = -1;
    while (fgets(line, sizeof line, f)) {
        if (strncmp(line, k, kl) || line[kl] != '=') continue;
        char *v = line + kl + 1, *e = v + strlen(v);
        while (e > v && (e[-1] == '\n' || e[-1] == '\r')) *--e = 0;
        if (out && n) snprintf(out, n, "%s", v);
        found = 0;
        break;
    }
    fclose(f);
    return found;
}

void daemon_kick(void)
{
    long pid = daemon_pid();
    if (pid > 0) kill((pid_t)pid, SIGHUP);
}

int app_get(int argc, char **argv)
{
    if (argc < 3) { printf("用法: get <键>\n"); return 1; }
    char v[256];
    if (conf_key(argv[2], v, sizeof v) < 0) {
        printf("\n");
        return 1;
    }
    printf("%s\n", v);
    return 0;
}

int app_set(int argc, char **argv)
{
    if (argc < 4) { printf("用法: set <键> <值>\n"); return 1; }
    const char *k = argv[2], *v = argv[3];
    for (const char *p = k; *p; p++) {
        if (!((*p >= 'a' && *p <= 'z') || *p == '_')) {
            printf("键名只能是小写字母和下划线: %s\n", k);
            return 1;
        }
    }
    if (state_set(k, v) < 0) { printf("写入失败: %s=%s\n", k, v); return 1; }
    conf_load();
    daemon_kick();
    printf("%s=%s\n", k, v);
    return 0;
}

/* 与 sd_do_logs 的过滤规则一致 */
int log_line_match(const char *l, int mode)
{
    switch (mode) {
        case 1: return strstr(l, " E [") != NULL;
        case 2: return strstr(l, " E [") != NULL || strstr(l, " W [") != NULL;
        case 0: return strstr(l, " E [") != NULL || strstr(l, " W [") != NULL ||
                       strstr(l, " I [") != NULL;
        default: return 1;
    }
}

int app_log(int argc, char **argv)
{
    const char *arg = argc > 2 ? argv[2] : "";
    int mode = 0, n = 40, sect = 0;
    if (!strcmp(arg, "e") || !strcmp(arg, "E")) mode = 1;
    else if (!strcmp(arg, "w") || !strcmp(arg, "W")) mode = 2;
    else if (!strcmp(arg, "boot")) { sect = 1; }
    else if (!strcmp(arg, "daemon")) { sect = 2; }
    else if (!strcmp(arg, "d") || !strcmp(arg, "D") || !*arg) mode = 3;
    else {
        char *e = NULL;
        long v = strtol(arg, &e, 10);
        if (e != arg && *e == 0) { n = (int)v; mode = 3; }  /* 纯数字：tail -n */
        else { n = 60; mode = 3; }                          /* 其它参数：整段尾部 */
    }
    if (n < 1) n = 1;

    int fd = open(g_log, O_RDONLY | O_CLOEXEC);
    if (fd < 0) { printf("（还没有日志）\n"); return 0; }
    long sz = lseek(fd, 0, SEEK_END);
    if (sz < 0) sz = 0;
    if (sz > (1 << 20)) sz = 1 << 20;
    lseek(fd, -sz, SEEK_END);
    char *buf = malloc((size_t)sz + 1);
    if (!buf) { close(fd); return 1; }
    ssize_t r = read(fd, buf, (size_t)sz);
    close(fd);
    if (r < 0) r = 0;
    buf[r] = 0;

    /* 切行，只留指针 */
    int cap = 256, cnt = 0;
    char **ln = malloc(sizeof(char *) * (size_t)cap);
    if (!ln) { free(buf); return 1; }
    char *p = buf;
    while (*p) {
        char *nl = strchr(p, '\n');
        if (cnt == cap) {
            cap *= 2;
            char **t = realloc(ln, sizeof(char *) * (size_t)cap);
            if (!t) break;
            ln = t;
        }
        ln[cnt++] = p;
        if (!nl) break;
        *nl = 0;
        p = nl + 1;
    }

    int start = 0;
    if (sect) {
        /* 取最后一个段头，与 awk 'f=1' 每次匹配都重置起点一致 */
        const char *tag = sect == 1 ? "| boot |" : "| daemon |";
        start = 0;
        for (int i = cnt - 1; i >= 0; i--) {
            if (strstr(ln[i], tag)) { start = i; break; }
        }
        n = 120;
    }

    int *idx = malloc(sizeof(int) * (size_t)(cnt > 0 ? cnt : 1));
    if (!idx) { free(ln); free(buf); return 1; }
    int k = 0;
    for (int i = start; i < cnt; i++) {
        if (sect || log_line_match(ln[i], mode)) idx[k++] = i;
    }
    int f = k > n ? k - n : 0;
    for (int i = f; i < k; i++) printf("%s\n", ln[idx[i]]);

    free(idx);
    free(ln);
    free(buf);
    return 0;
}

/* ============================================================== 配置改写 */
/* 对应 lib/cfg/transform.sh 与 lib/cfg/mount.sh。shell 版靠 sed/awk/find 拼，
 * 这里全部内联：文本改写走内存逐行替换，挂载走 mount(2)/setxattr，
 * NoMount / Magic Mount 走 fork+exec 调它们的 CLI。
 *
 * 目录约定与 shell 一致：
 *   $MODDIR/files/<rel>      改写产物（不可写时退到 $DATA/overrides）
 *   $DATA/backup/<rel>       原件备份（只给人手取，模块不自动回滚）
 *   $MODDIR/system/<rel>     元模块镜像
 *   $DATA/nm.list            注入清单
 *   $DATA/built.id           生成指纹
 *   $DATA/mounts.list        bind mount 清单
 */

/* 定义在配置运行时辅助段，这里先用 */
int state_int(const char *k, int def, int lo, int hi);

/* 与 SD_CFG_DIRS 同序；值是相对根的前缀，真机上拼上 g_sys（测试用临时根） */
const char *CFG_DIRS[] = {
    "/vendor/etc", "/odm/etc", "/my_stock/etc", "/my_product/etc",
    "/system/vendor/etc", "/system/system_ext/etc", "/vendor/qti/etc", NULL
};

void dir_of(const char *path, char *out, size_t n)
{
    snprintf(out, n, "%s", path);
    char *s = strrchr(out, '/');
    if (s && s != out) *s = 0;
    else snprintf(out, n, "/");
}

void mkdir_for(const char *path)
{
    char d[MAXPATH + 64];
    dir_of(path, d, sizeof d);
    mkdir_p(d);
}

int copy_file(const char *src, const char *dst)
{
    int in = open(src, O_RDONLY | O_CLOEXEC);
    if (in < 0) return -1;
    mkdir_for(dst);
    int out = open(dst, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (out < 0) { close(in); return -1; }
    char buf[8192];
    ssize_t n;
    int rc = 0;
    while ((n = read(in, buf, sizeof buf)) > 0) {
        ssize_t off = 0;
        while (off < n) {
            ssize_t w = write(out, buf + off, (size_t)(n - off));
            if (w <= 0) { rc = -1; break; }
            off += w;
        }
        if (rc) break;
    }
    if (rc == 0 && n < 0) rc = -1;
    close(in);
    close(out);
    return rc;
}

/* 逐字节比较；两边任意一边打不开都算「不同」 */
int same_file(const char *a, const char *b)
{
    int fa = open(a, O_RDONLY | O_CLOEXEC), fb = open(b, O_RDONLY | O_CLOEXEC);
    if (fa < 0 || fb < 0) { if (fa >= 0) close(fa); if (fb >= 0) close(fb); return 0; }
    char ba[8192], bb[8192];
    int same = 1;
    for (;;) {
        ssize_t na = read(fa, ba, sizeof ba);
        if (na < 0) { same = 0; break; }
        ssize_t got = 0;
        while (got < na) {
            ssize_t r = read(fb, bb + got, (size_t)(na - got));
            if (r <= 0) break;
            got += r;
        }
        if (got != na) { same = 0; break; }
        if (na == 0) break;
        if (memcmp(ba, bb, (size_t)na)) { same = 0; break; }
    }
    close(fa);
    close(fb);
    return same;
}

void rm_rf(const char *p)
{
    struct stat st;
    if (lstat(p, &st) != 0) return;
    if (!S_ISDIR(st.st_mode)) { unlink(p); return; }
    DIR *d = opendir(p);
    if (d) {
        struct dirent *de;
        char q[MAXPATH + 64];
        while ((de = readdir(d))) {
            if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..")) continue;
            snprintf(q, sizeof q, "%s/%s", p, de->d_name);
            rm_rf(q);
        }
        closedir(d);
    }
    rmdir(p);
}

typedef int (*walk_cb)(const char *path, void *ud);

void walk_dir(const char *dir, int depth, int maxdepth, walk_cb cb, void *ud)
{
    DIR *d = opendir(dir);
    if (!d) return;
    struct dirent *de;
    char q[MAXPATH + 96];
    while ((de = readdir(d))) {
        if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..")) continue;
        struct stat st;
        snprintf(q, sizeof q, "%s/%s", dir, de->d_name);
        if (lstat(q, &st) != 0) continue;
        if (S_ISDIR(st.st_mode)) {
            if (depth + 1 < maxdepth) walk_dir(q, depth + 1, maxdepth, cb, ud);
        } else if (S_ISREG(st.st_mode)) {
            cb(q, ud);
        }
    }
    closedir(d);
}

/* 把 s 里所有 pat 换成 rep；word_before 为真时要求命中点前一字符是 [A-Za-z_]，
 * 与 sed 的 \([A-Za-z_]\{1,\}="\)true\("\) 等价（属性名首字符受限，末尾必须落在类内）。 */
char *str_repl(const char *s, const char *pat, const char *rep, int word_before)
{
    size_t n = strlen(s), pl = strlen(pat), rl = strlen(rep);
    size_t cap = n + 64, len = 0;
    char *out = malloc(cap);
    if (!out) return NULL;
    const char *p = s;
    int guard = 0;
    while (*p && guard++ < 4096) {
        const char *hit = strstr(p, pat);
        if (!hit) break;
        if (word_before && (hit == s || !(isalpha((unsigned char)hit[-1]) || hit[-1] == '_'))) {
            size_t seg = (size_t)(hit - p) + 1;
            if (len + seg + 1 > cap) {
                cap = (len + seg + 1) * 2;
                char *t = realloc(out, cap);
                if (!t) { free(out); return NULL; }
                out = t;
            }
            memcpy(out + len, p, seg);
            len += seg;
            p += seg;
            continue;
        }
        size_t seg = (size_t)(hit - p);
        if (len + seg + rl + 1 > cap) {
            cap = (len + seg + rl + 1) * 2;
            char *t = realloc(out, cap);
            if (!t) { free(out); return NULL; }
            out = t;
        }
        memcpy(out + len, p, seg);
        len += seg;
        memcpy(out + len, rep, rl);
        len += rl;
        p = hit + pl;
    }
    size_t rest = strlen(p);
    if (len + rest + 1 > cap) {
        cap = len + rest + 1;
        char *t = realloc(out, cap);
        if (!t) { free(out); return NULL; }
        out = t;
    }
    memcpy(out + len, p, rest);
    len += rest;
    out[len] = 0;
    return out;
}

/* 反复替换到不再变化（一行里可能有多处 true）；失败返回原串 */
char *str_repl_g(char *s, const char *pat, const char *rep, int word_before)
{
    for (int i = 0; i < 64 && s; i++) {
        char *t = str_repl(s, pat, rep, word_before);
        if (!t) return s;
        if (!strcmp(t, s)) { free(t); return s; }
        free(s);
        s = t;
        if (!strstr(s, pat)) break;
        /* 替换结果还可能含 pat（rep 包含 pat 时会死循环），交给上限 */
        if (strstr(rep, pat)) break;
    }
    return s;
}

/* 扫整份文件取最大 fps；没有 fps 属性返回 -1。小数按数值比较（90.5 > 90）。 */
static double xf_fps_max(const char *src)
{
    FILE *f = fopen(src, "r");
    if (!f) return -1;
    char *line = NULL;
    size_t cap = 0;
    double max = -1;
    while (getline(&line, &cap, f) > 0) {
        char *q = line;
        while ((q = strstr(q, "fps=\""))) {
            char *num = q + 5, *e = num;
            while (*e >= '0' && *e <= '9') e++;
            if (*e == '.' && e[1] >= '0' && e[1] <= '9') {
                e++;
                while (*e >= '0' && *e <= '9') e++;
            }
            if (*e != '"') { q = num; continue; }
            double v = atof(num);
            if (v > max) max = v;
            q = e;
        }
    }
    free(line);
    fclose(f);
    return max;
}

char *xf_line(char *l, int kind, const char *sn, double fps_tgt)
{
    switch (kind) {
    case XF_HIGHTEMP:
        l = str_repl_g(l, "=\"true\"", "=\"false\"", 1);
        l = str_repl_g(l, ">true<", ">false<", 0);
        return l;
    case XF_CONTROL:
        return str_repl_g(l, "=\"true\"", "=\"false\"", 1);
    case XF_LEGACY:
        if (strchr(l, 'E') || strchr(l, 'e')) l = str_repl_g(l, ">1<", ">0<", 0);
        return l;
    case XF_JSON:
        return str_repl_g(l, "150,450]", "150,550]", 0);
    case XF_FPS: {
        /* 统一写 144：越界值在 ColorOS 里等于「不限制」，系统拿不到该档会保持最高档。
         * 3.2.42 曾改成「文件内最大值 120」，实测反而锁到 60 帧，这里回滚。
         * fps_tgt 参数保留仅为兼容调用点，不再使用。 */
        (void)fps_tgt;
        char tgt[24];
        snprintf(tgt, sizeof tgt, "144");
        size_t tlen = strlen(tgt);
        char *q = l;
        while ((q = strstr(q, "fps=\""))) {
            char *num = q + 5, *e = num;
            while (*e >= '0' && *e <= '9') e++;
            if (*e == '.' && e[1] >= '0' && e[1] <= '9') {
                e++;
                while (*e >= '0' && *e <= '9') e++;
            }
            if (*e != '"') { q = num; continue; }
            size_t pre = (size_t)(num - l), suf = strlen(e);
            char *nl = malloc(pre + tlen + suf + 1);
            if (!nl) return l;
            memcpy(nl, l, pre);
            memcpy(nl + pre, tgt, tlen);
            memcpy(nl + pre + tlen, e, suf + 1);
            free(l);
            l = nl;
            q = l + pre + tlen;
        }
        return l;
    }
    case XF_QEGA: {
        char *q = strstr(l, "SkinTemperatureNode:");
        if (q) {
            char *r = q + strlen("SkinTemperatureNode:");
            while (*r == ' ' || *r == '\t') r++;
            if (!strncmp(r, "xo-therm", 8)) {
                size_t pre = (size_t)(r - l);
                char *nl = malloc(pre + strlen(sn) + strlen(r + 8) + 1);
                if (nl) {
                    memcpy(nl, l, pre);
                    strcpy(nl + pre, sn);
                    strcat(nl, r + 8);
                    free(l);
                    l = nl;
                }
            }
        }
        /* 100001<TAB>hok<TAB>48000<TAB>1200 → 180001 同分隔 hok 55000 2000 */
        if (!strncmp(l, "100001", 6) && (l[6] == ' ' || l[6] == '\t')) {
            char *p = l + 6;
            while (*p == ' ' || *p == '\t') p++;
            if (!strncmp(p, "hok", 3)) {
                char *q2 = p + 3;
                while (*q2 == ' ' || *q2 == '\t') q2++;
                if (!strncmp(q2, "48000", 5)) {
                    char *r2 = q2 + 5;
                    while (*r2 == ' ' || *r2 == '\t') r2++;
                    if (!strncmp(r2, "1200", 4)) {
                        memcpy(l, "180001", 6);
                        memcpy(q2, "55000", 5);
                        memcpy(r2, "2000", 4);
                        /* 55000 比 48000 长 1 位、2000 比 1200 长 1 位，剩余部分右移：
                         * 因为这里只覆盖前 4/5 字节而不增删字符，原有分隔空格会被吃掉，
                         * 但那几位本来就是分隔符，语义（四列）不变。 */
                    }
                }
            }
        }
        /* 0<TAB>adaptive 行里的 50000 提到 55000（只第一处） */
        if (l[0] == '0' && (l[1] == ' ' || l[1] == '\t')) {
            char *p = l + 1;
            while (*p == ' ' || *p == '\t') p++;
            if (!strncmp(p, "adaptive", 8)) {
                char *f = strstr(l, "50000");
                if (f) memcpy(f, "55000", 5);
            }
        }
        return l;
    }
    default:
        return l;
    }
}

int xf_kind(const char *name)
{
    size_t n = strlen(name);
    if (!strncmp(name, "sys_high_temp_protect_", 22) && n > 4 && !strcmp(name + n - 4, ".xml"))
        return XF_HIGHTEMP;
    if (!strncmp(name, "sys_thermal_control_config", 26) && n > 4 && !strcmp(name + n - 4, ".xml"))
        return XF_CONTROL;
    if (!strcmp(name, "thermallevel_to_fps.xml")) return XF_FPS;
    if (!strcmp(name, "sys_thermal_config.xml")) return XF_LEGACY;
    if (!strcmp(name, "devices_config.json")) return XF_JSON;
    if (!strcmp(name, "QEGA_Config.txt")) return XF_QEGA;
    if (!strncmp(name, "charging_", 9) && n > 4 && !strcmp(name + n - 4, ".txt")) return XF_CURVE;
    return XF_NONE;
}

/* XML 配平：开标签数（排除自闭合）与闭标签数相等 */
int xml_balanced(const char *path)
{
    FILE *f = fopen(path, "r");
    if (!f) return 1;
    int o = 0, c = 0;
    int ch;
    while ((ch = fgetc(f)) != EOF) {
        if (ch != '<') continue;
        int nx = fgetc(f);
        if (nx == '/') {
            c++;
            while ((ch = fgetc(f)) != EOF && ch != '>') { }
            continue;
        }
        if (isalpha(nx) || nx == '_') {
            int last = nx;
            while ((ch = fgetc(f)) != EOF && ch != '>') last = ch;
            if (last != '/') o++;
            continue;
        }
    }
    fclose(f);
    return o == c;
}

/* 不少 ROM 的温控 XML 带 UTF-8 BOM（EF BB BF），这时首字节是 0xEF 而不是 '<' */
int xml_lead_ok(const char *path)
{
    unsigned char b[4] = { 0 };
    FILE *f = fopen(path, "r");
    if (!f) return 0;
    size_t n = fread(b, 1, 4, f);
    fclose(f);
    if (n >= 1 && b[0] == '<') return 1;
    if (n >= 4 && b[0] == 0xEF && b[1] == 0xBB && b[2] == 0xBF && b[3] == '<') return 1;
    return 0;
}

long count_tags(const char *path)
{
    FILE *f = fopen(path, "r");
    if (!f) return 0;
    long n = 0;
    int ch;
    while ((ch = fgetc(f)) != EOF) {
        if (ch != '<') continue;
        int nx = fgetc(f);
        if (nx == '/') {
            int nn = fgetc(f);
            if (isalpha(nn) || nn == '_') n++;
            continue;
        }
        if (isalpha(nx) || nx == '_') n++;
    }
    fclose(f);
    return n;
}

long count_braces(const char *path)
{
    FILE *f = fopen(path, "r");
    if (!f) return 0;
    long n = 0;
    int ch;
    while ((ch = fgetc(f)) != EOF)
        if (ch == '{' || ch == '}') n++;
    fclose(f);
    return n;
}

int verify_xml(const char *src, const char *dst)
{
    struct stat st;
    if (stat(dst, &st) != 0 || st.st_size == 0) {
        log_msg("W", "override", "校验失败(空文件): %s", dst);
        return 1;
    }
    if (!xml_lead_ok(dst)) {
        log_msg("W", "override", "校验失败(非 XML): %s", dst);
        return 1;
    }
    if (!xml_balanced(src)) {
        log_msg("W", "override", "校验失败(原件不配平，拒绝): %s", src);
        return 1;
    }
    if (!xml_balanced(dst)) {
        log_msg("W", "override", "校验失败(产物不配平): %s", dst);
        return 1;
    }
    long a = count_tags(src), b = count_tags(dst);
    if (a != b) {
        log_msg("W", "override", "校验失败(标签数 %ld → %ld): %s", a, b, dst);
        return 1;
    }
    return 0;
}

int verify_json(const char *src, const char *dst)
{
    struct stat st;
    if (stat(dst, &st) != 0 || st.st_size == 0) return 1;
    long a = count_braces(src), b = count_braces(dst);
    if (a != b) {
        log_msg("W", "override", "校验失败(括号数 %ld → %ld): %s", a, b, dst);
        return 1;
    }
    return 0;
}

/* 温度曲线检测 + 平移。返回 0 已写；2 主动跳过；1 失败 */
int xf_curve(const char *src, const char *dst, int off)
{
    FILE *f = fopen(src, "r");
    if (!f) return 1;
    char *line = NULL;
    size_t cap = 0;
    ssize_t n;
    long rows = 0, nz = 0, mx = 0, prev = -1;
    int dir = 0, ok = 1;

    while ((n = getline(&line, &cap, f)) > 0) {
        long a, b, c;
        if (sscanf(line, "%ld,%ld,%ld", &a, &b, &c) != 3) continue;
        char *p = line;
        int cols = 1;
        while (*p) {
            if (*p == ',') cols++;
            else if (*p != '\n' && *p != '\r' && (*p < '0' || *p > '9')) { cols = -1; break; }
            p++;
        }
        if (cols != 3) continue;
        rows++;
        if (a > 600) { ok = 0; continue; }
        if (a == 0) continue;
        if (nz > 0) {
            if (a > prev) { if (dir < 0) ok = 0; dir = 1; }
            else if (a < prev) { if (dir > 0) ok = 0; dir = -1; }
        }
        prev = a;
        nz++;
        if (a > mx) mx = a;
    }
    free(line);
    fclose(f);

    if (rows == 0) return 2;
    if (!ok || nz < 2 || mx < 100) return 2;

    f = fopen(src, "r");
    FILE *o = fopen(dst, "w");
    if (!f || !o) { if (f) fclose(f); if (o) fclose(o); return 1; }
    line = NULL;
    cap = 0;
    while ((n = getline(&line, &cap, f)) > 0) {
        long a, b, c;
        if (sscanf(line, "%ld,%ld,%ld", &a, &b, &c) == 3) {
            char *p = line;
            int cols = 1;
            while (*p) {
                if (*p == ',') cols++;
                else if (*p != '\n' && *p != '\r' && (*p < '0' || *p > '9')) { cols = -1; break; }
                p++;
            }
            if (cols == 3) {
                long v = a + off;
                if (v > 600) v = 600;
                char nb[64];
                int m = snprintf(nb, sizeof nb, "%ld,%ld,%ld\n", v, b, c);
                fwrite(nb, 1, (size_t)m, o);
                continue;
            }
        }
        fputs(line, o);
    }
    free(line);
    fclose(f);
    if (fclose(o) != 0) return 1;
    return 0;
}

/* 返回：0 成功；1 真失败；2 主动跳过；3 无差异 */
int transform_one(const char *src, const char *dst)
{
    if (access(src, R_OK) != 0) return 2;

    const char *name = strrchr(src, '/');
    name = name ? name + 1 : src;
    int kind = xf_kind(name);
    if (kind == XF_NONE) return 1;

    char tmp[MAXPATH + 96];
    snprintf(tmp, sizeof tmp, "%s.sdtmp", dst);
    mkdir_for(tmp);

    int rc = 0;
    if (kind == XF_CURVE) {
        rc = xf_curve(src, tmp, state_int("curve_offset", 120, 0, 300));
    } else {
        FILE *in = fopen(src, "r");
        FILE *out = fopen(tmp, "w");
        if (!in || !out) {
            if (in) fclose(in);
            if (out) fclose(out);
            unlink(tmp);
            return (in ? 2 : 1);
        }
        char sn[16] = "xo-therm";
        if (g_c.batt_spoof > 0) snprintf(sn, sizeof sn, "battery");
        double fps_tgt = -1;
        if (kind == XF_FPS) fps_tgt = xf_fps_max(src);
        char *raw = NULL, *line = NULL;
        size_t cap = 0;
        ssize_t n;
        while ((n = getline(&raw, &cap, in)) > 0) {
            /* xf_line 会就地扩容并 free 旧指针，所以每行都给一份独立副本，
             * getline 的缓冲区始终归自己管 */
            line = strdup(raw);
            if (!line) break;
            line = xf_line(line, kind, sn, fps_tgt);
            fputs(line, out);
            free(line);
        }
        free(raw);
        fclose(in);
        if (fclose(out) != 0) rc = 1;
    }

    if (rc != 0) {
        unlink(tmp);
        if (rc == 2) {
            log_msg("W", "override", "跳过改写(格式不符): %s", src);
            return 2;
        }
        log_msg("E", "override", "改写失败: %s", src);
        return 1;
    }

    if (kind == XF_JSON) {
        if (verify_json(src, tmp)) { unlink(tmp); return 1; }
    } else if (kind == XF_CURVE || kind == XF_QEGA) {
        struct stat st;
        if (stat(tmp, &st) != 0 || st.st_size == 0) { unlink(tmp); return 1; }
    } else {
        if (verify_xml(src, tmp)) { unlink(tmp); return 1; }
    }

    if (same_file(tmp, src)) {
        unlink(tmp);
        log_msg("W", "override", "改写无差异: %s（目标值已是期望值，或格式不匹配）", src);
        return 3;
    }
    if (rename(tmp, dst) != 0) {
        /* 跨分区/目录不可写：退回拷贝 */
        if (copy_file(tmp, dst) != 0) { unlink(tmp); return 1; }
        unlink(tmp);
    }
    return 0;
}

