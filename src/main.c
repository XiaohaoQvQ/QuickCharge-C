#include "qcmon.h"

int main(int argc, char **argv)
{
    const char *d = getenv("SD_DATA");
    if (d && *d) snprintf(g_data, sizeof g_data, "%s", d);
    /* 元模块目录的父路径，测试时指到临时根，真机默认 /data/adb */
    const char *ab = getenv("SD_ADB");
    if (ab && *ab) snprintf(g_adb, sizeof g_adb, "%s", ab);
    const char *sr = getenv("SD_SYSROOT");
    if (sr && *sr) snprintf(g_sys, sizeof g_sys, "%s", sr);
    /* SD_MODDIR 是正式名；MODDIR 兼容 2.9.43 的 service.sh 只导出了 MODDIR；
     * MODPATH 是 Magisk 安装期（customize.sh）的解压目录 */
    const char *md = getenv("SD_MODDIR");
    if (!md || !*md) md = getenv("MODDIR");
    if (!md || !*md) md = getenv("MODPATH");
    if (md && *md) snprintf(g_moddir, sizeof g_moddir, "%s", md);

    paths_init();
    tz_init();
    mkdir_p(g_data);
    mkdir_p(g_run);

    if (argc > 1) {
        if (!strcmp(argv[1], "-v") || !strcmp(argv[1], "--version") ||
            !strcmp(argv[1], "ver") || !strcmp(argv[1], "version")) {
            printf("qcmon %s\n", VER);
            return 0;
        }
        conf_load();
        if (!strcmp(argv[1], "install")) return app_install();
        if (!strcmp(argv[1], "post-fs-data") || !strcmp(argv[1], "pfs")) return app_pfs();
        if (!strcmp(argv[1], "service")) return app_service();
        if (!strcmp(argv[1], "uninstall")) return app_uninstall();
        if (!strcmp(argv[1], "help") || !strcmp(argv[1], "-h") || !strcmp(argv[1], "--help")) {
            app_help();
            return 0;
        }
        if (!strcmp(argv[1], "check")) { app_check(); return 0; }
        if (!strcmp(argv[1], "cfg")) return app_cfg();
        if (!strcmp(argv[1], "mount")) return app_mount_cmd();
        if (!strcmp(argv[1], "umount")) return app_umount_cmd();
        if (!strcmp(argv[1], "rebuild")) return app_rebuild_cmd();
        if (!strcmp(argv[1], "ovr") || !strcmp(argv[1], "overrides")) return app_ovr(argc, argv);
        if (!strcmp(argv[1], "ovp")) return app_ovp(argc, argv);
        if (!strcmp(argv[1], "boost")) return app_boost(argc, argv);
        if (!strcmp(argv[1], "status")) { app_status(); return 0; }
        if (!strcmp(argv[1], "json")) { app_json(); return 0; }
        if (!strcmp(argv[1], "power")) return app_power();
        if (!strcmp(argv[1], "env")) return app_env();
        if (!strcmp(argv[1], "probe")) return app_probe();
        if (!strcmp(argv[1], "diag")) return app_diag(argc, argv);
        if (!strcmp(argv[1], "tiers")) return app_tiers();
        if (!strcmp(argv[1], "snap")) return app_snap();
        if (!strcmp(argv[1], "restart")) return app_restart();
        if (!strcmp(argv[1], "reboot-safe")) return app_reboot_safe();
        if (!strcmp(argv[1], "reset")) return app_reset();
        if (!strcmp(argv[1], "menu")) return app_menu();
        if (!strcmp(argv[1], "ufcs")) return app_ufcs(argc, argv);
        if (!strcmp(argv[1], "get")) return app_get(argc, argv);
        if (!strcmp(argv[1], "set")) return app_set(argc, argv);
        if (!strcmp(argv[1], "log") || !strcmp(argv[1], "logs")) return app_log(argc, argv);
        if (!strcmp(argv[1], "temp")) {
            if (argc < 3) { printf("用法: temp <off|static|charge> [℃]\n"); return 1; }
            return set_temp(argv[2], argc > 3 ? argv[3] : NULL);
        }
        if (!strcmp(argv[1], "shell")) {
            const char *v = argc > 2 ? argv[2] : "";
            if (!*v || !strcmp(v, "off")) return set_temp("off", NULL);
            return set_temp("static", v);
        }
        if (!strcmp(argv[1], "core")) return set_scope(SC_CORE, argc > 2 ? argv[2] : "off");
        if (!strcmp(argv[1], "noncore")) return set_scope(SC_NONCORE, argc > 2 ? argv[2] : "off");
        if (!strcmp(argv[1], "base")) return set_base(argc > 2 ? argv[2] : "");
        if (!strcmp(argv[1], "pscale")) return set_pscale(argc > 2 ? argv[2] : "100");
        if (!strcmp(argv[1], "batt")) return set_batt(argc > 2 ? argv[2] : "off");
        if (!strcmp(argv[1], "unlock")) return set_unlock(argc > 2 ? argv[2] : "on");
        if (!strcmp(argv[1], "cool")) return set_cool(argc > 2 ? argv[2] : "on");
        if (!strcmp(argv[1], "cells")) return set_cells(argc > 2 ? argv[2] : "auto");
        if (!strcmp(argv[1], "level")) return set_level(argc > 2 ? argv[2] : "on");
        if (!strcmp(argv[1], "hz")) return set_hz(argc > 2 ? argv[2] : "off", argc > 3 ? argv[3] : NULL);
        if (!strcmp(argv[1], "hzguard")) return set_hzguard(argc > 2 ? argv[2] : "on");
        if (!strcmp(argv[1], "zones")) {
            zones_scan();
            for (int i = 0; i < g_zn; i++)
                printf("%-28s cls=%-8s temp=%d\n", g_z[i].type, CLS_NAME[g_z[i].cls], zone_temp(&g_z[i]));
            return 0;
        }
        if (!strcmp(argv[1], "bench")) {
            int n = argc > 2 ? atoi(argv[2]) : 50;
            if (n < 1) n = 1;
            zones_scan();
            struct timespec t0, t1;
            clock_gettime(CLOCK_MONOTONIC, &t0);
            for (int i = 0; i < n; i++) { int ch = 0; loop_once(&ch); }
            clock_gettime(CLOCK_MONOTONIC, &t1);
            double ms = ((t1.tv_sec - t0.tv_sec) * 1000.0 + (t1.tv_nsec - t0.tv_nsec) / 1e6) / n;
            printf("%d 轮，平均 %.3f ms/轮（%d 温区，tick=%ds）\n", n, ms, g_zn, g_c.tick);
            return 0;
        }
        if (!strcmp(argv[1], "once")) {
            zones_scan();
            int out = shell_target();
            printf("zones=%d mode=%s real=%s lim=%s zone=%s out=%s\n",
                   g_zn, g_c.temp_mode,
                   g_tl_real[0] ? g_tl_real : "-",
                   g_tl_lim[0] ? g_tl_lim : "-",
                   g_tl_zone[0] ? g_tl_zone : "-", g_tl_out);
            (void)out;
            return 0;
        }
        if (!strcmp(argv[1], "chg")) {
            /* 现场读一次充电快照，不写日志，供 action.sh / 面板用 */
            zones_scan();
            screen_tick();
            screen_tick();
            char line[384];
            chg_line(line, sizeof line, NULL, 0);
            printf("%s\n", line);
            return 0;
        }
        if (!strcmp(argv[1], "sensor")) {
            zones_scan();
            /* 守护里靠"连续两次读到暗"确认息屏；单次命令没有历史，直接采两次 */
            screen_tick();
            screen_tick();
            char st[32];
            batt_status(st, sizeof st);
            int charging = !strcmp(st, "Charging") || !strcmp(st, "Full");
                    scr_tick();
            cool_tick();
            batt_sp_guard();
            if (!strcmp(g_c.temp_mode, "static")) shell_emul(shell_target());
            else if (!strcmp(g_c.temp_mode, "charge")) charge_tick();
            hb_write();
            telemetry();
            sync_desc();
            char b[320];
            read_line(g_sensor, b, sizeof b);
            printf("sensor: %s\nscreen=%d charging=%d emul=%d\n", b, g_screen_on, charging, g_emul_ok);
            return 0;
        }
    }

    /* 通道闸：qcmon 只属于 channel=c 的包。shell 包里出现 qcmon 一定是残留
     * （旧包没删干净、C 包刷回 shell 包、手动执行过）。两个守护共用 run/ 下的
     * scr.orig / fcc.norm / unlock.orig，会互相覆盖备份；≤3.1.12 的 qcmon 还会
     * 写 cool_down，能把 VOOC 直接打到 2W 档 —— 3.1.13 的 PLG110 日志里那两套
     * 「熄屏/亮屏」就是双守护的证据。 */
    {
        char ch[16] = "";
        if (prop_key("channel", ch, sizeof ch) != 0 || strcmp(ch, "c")) {
            log_msg("E", "daemon",
                    "channel=%s 不是 c，qcmon 拒绝启动（避免与 shell 守护双写日志与备份）",
                    ch[0] ? ch : "缺失");
            return 0;
        }
    }

    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_term;
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGINT, &sa, NULL);
    /* daemon_kick 用 SIGHUP 通知守卫重载；注册成 on_term 时，每次改设置都会
     * 把守护杀掉并走 restore_all，用户看到的是「设完温度立刻变回真实值」。 */
    sa.sa_handler = on_usr1;
    sigaction(SIGHUP, &sa, NULL);
    sigaction(SIGUSR1, &sa, NULL);   /* action.sh 每改一次配置都会发，不能让它退出 */

    conf_load();
    lock_acquire();
    uf_recover();      /* 上次崩在接管中途：先撤票，再允许一切重来 */
    curr_prepare();
    zones_scan();
    sync_desc();
    /* 开机编排：全新安装（没有指纹、没有产物、也没有注入）时才生成，其余情况
     * 只做挂载/补注入。避免守护重启把用户/元模块现有的覆盖层当成「过期」重建。 */
    if (!g_c.overrides_off) {
        if (!f_exists(g_built) && ovr_count() == 0 && f_size(g_nm_list) <= 0 &&
            !f_exists(g_nm_root))
            build_overrides();
        mount_overrides();
    }
    /* 先脱离 WebUI 的进程组：不然 KSU 一退出，守护跟着整组被杀 */
    daemon_detach_env();
    log_msg("I", "daemon", "qcmon %s 启动：tick=%ds mode=%s", VER, g_c.tick, g_c.temp_mode);
    /* 混合安装（二进制新、脚本旧）只能靠这行反推跑的是哪份代码 */
    {
        char fp[128], dv[MAXPATH + 32];
        cfg_fingerprint(fp, sizeof fp);
        snprintf(dv, sizeof dv, "%s/daemon.ver", g_run);
        {
            char b[192];
            snprintf(b, sizeof b, "%s-%s\n", VER, fp);
            write_str(dv, b);
        }
        log_msg("I", "daemon", "代码指纹 %s-%s", VER, fp);
    }
    if (g_c.log_level >= 1) log_env();
    hz_boot();

    while (!g_stop) {
        if (!mod_present()) {
            log_msg("I", "daemon", "模块目录已移除，守护退出");
            break;
        }
        int changed = 0;
        int sec = loop_once(&changed);
        if (changed) sync_desc();
        if (g_tick_n % 12 == 3) sync_desc();

        /* 2 秒切片：UFCS 的调流与掉功率取证都需要比 tick 更密的采样。
         * 重活仍在 loop_once 里，这里只跑两个轻量 watcher。 */
        int left = sec;
        while (left > 0 && !g_stop && !g_reload) {
            int step = left > 2 ? 2 : left;
            struct timespec ts = { step, 0 };
            while (!g_stop && !g_reload) {
                if (nanosleep(&ts, &ts) == 0) break;
                if (errno != EINTR) break;
            }
            left -= step;
            if (g_stop || g_reload) break;
            uf_tick();
            pwr_drop_watch();
            ovp_tick();
            boost_hold();
        }
        if (g_reload) {
            g_reload = 0;
            log_msg("I", "daemon", "收到重载信号，立即刷新参数");
            zones_scan();
        }
    }

    restore_all();
    lock_release();
    log_msg("I", "daemon", "守护已停止");
    return 0;
}
