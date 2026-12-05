#include "qcmon.h"

/* ---------------- 生命周期 ---------------- */

int app_restart(void)
{
    daemon_stop();
    ensure_daemon();
    if (daemon_pid() > 0) { printf("守护已重启\n"); return 0; }
    /* 守护要 1~2 秒才把 pid 写下来，别急着判失败 */
    for (int i = 0; i < 20 && daemon_pid() <= 0; i++) usleep(100000);
    if (daemon_pid() > 0) { printf("守护已重启\n"); return 0; }
    sync_desc();
    printf("守护启动失败（残留锁已清）。再执行一次 restart；仍失败用 qcmon log e 20 查看原因\n");
    return 1;
}

int app_reboot_safe(void)
{
    char p[MAXPATH + 32];
    snprintf(p, sizeof p, "%s/boot.count", g_data);
    write_str(p, "0\n");
    snprintf(p, sizeof p, "%s/mw.hold", g_run); unlink(p);
    snprintf(p, sizeof p, "%s/mw.state", g_run); unlink(p);
    snprintf(p, sizeof p, "%s/phase.pfs", g_data);

    long sz = f_size(p);
    if (sz > 0 && sz < 4096) {
        char *b = malloc((size_t)sz + 1);
        if (b) {
            FILE *f = fopen(p, "r");
            size_t r = f ? fread(b, 1, (size_t)sz, f) : 0;
            if (f) fclose(f);
            b[r] = 0;
            char *hit = strstr(b, "step=safe-mode");
            if (hit) {
                memcpy(hit, "step=done       ", 16);
                write_str(p, b);
            }
            free(b);
        }
    }

    umount_overrides(0);
    build_overrides();
    mount_overrides();
    log_msg("I", "cmd", "已退出安全模式并重新挂载");
    printf("已退出安全模式并重新挂载\n");
    return 0;
}

int app_reset(void)
{
    daemon_stop();
    spoof_clear();
    shell_emul(0);
    umount_overrides(1);
    char p[MAXPATH + 32];
    snprintf(p, sizeof p, "%s/boot.count", g_data);
    write_str(p, "0\n");
    unlink(g_state);
    log_msg("I", "cmd", "已恢复初始状态");
    printf("已恢复初始状态，建议重启\n");
    return 0;
}

int app_snap(void)
{
    zones_scan();
    screen_tick();
    screen_tick();
    char st[24] = "";
    batt_status(st, sizeof st);
    int chg = !strcmp(st, "Charging") || !strcmp(st, "Full");
    chg_snapshot(chg);
    char line[384];
    chg_line(line, sizeof line, NULL, 0);
    printf("已写入日志：%s\n", line);
    return 0;
}

/* ------------------------------------------------------------- post-fs-data */

int app_pfs(void)
{
    char p[MAXPATH + 32];

    conf_load();
    log_reset_all();
    log_section("boot", "post-fs-data 启动");

    snprintf(p, sizeof p, "%s/hb", g_run); unlink(p);
    snprintf(p, sizeof p, "%s/sensor", g_run); unlink(p);
    stale_clean();

    /* 3.0.8 删掉了 horae 开关（只管性能/亮度，与充电无关） */
    {
        char hv[16];
        if (conf_key("horae", hv, sizeof hv) == 0) {
            if (!strcmp(hv, "0")) {
                if (system("setprop persist.sys.horae.enable 1 2>/dev/null") < 0) { }
                if (system("start horae 2>/dev/null") < 0) { }
                log_msg("I", "boot", "horae 开关已移除，恢复系统默认");
            }
            conf_del_key("horae");
        }
    }

    snprintf(p, sizeof p, "%s/boot.count", g_data);
    long cnt = f_num(p, 0) + 1;
    {
        char b[32];
        snprintf(b, sizeof b, "%ld\n", cnt);
        write_str(p, b);
    }
    snprintf(p, sizeof p, "%s/need_reboot", g_data);
    unlink(p);

    phase_write("zones");
    zones_scan();

    if (cnt > 3) {
        snprintf(p, sizeof p, "%s/mounts.list", g_data);
        write_str(p, "");
        phase_write("safe-mode");
        fprintf(stderr, "QC: 连续 %ld 次开机未完成，已跳过挂载（安全模式）\n", cnt);
        return 0;
    }

    log_msg("I", "boot", "模块=%s 覆盖层=%s", g_moddir[0] ? g_moddir : "?", g_overrides);

    if (g_c.overrides_off) {
        log_msg("I", "boot", "配置改写已关闭(overrides off)，跳过覆盖层");
        phase_write("done");
        return 0;
    }

    int need = 0;
    long fc = ovr_count();
    if (fc == 0) {
        need = 1;
        log_msg("I", "boot", "覆盖层为空(0 个文件)，现场生成");
    } else {
        char cur[64] = "", old[64] = "";
        cfg_fingerprint(cur, sizeof cur);
        read_line(g_built, old, sizeof old);
        if (cur[0] && strcmp(cur, old)) {
            need = 1;
            log_msg("I", "boot", "系统版本变化(%s → %s)，重建覆盖层", old[0] ? old : "未知", cur);
        } else {
            log_msg("I", "boot", "覆盖层 %ld 个文件，指纹一致，沿用", fc);
        }
    }

    if (need) {
        umount_overrides(0);
        phase_write("build");
        long t0 = (long)time(NULL);
        build_overrides();
        if ((long)time(NULL) - t0 > 10) log_msg("W", "boot", "配置生成耗时 %lds 偏长", (long)time(NULL) - t0);
    }

    phase_write("mount");
    mount_overrides();
    phase_write("done");
    log_msg("I", "boot", "post-fs-data 完成");
    return 0;
}

/* ---------------------------------------------------------------- service */

int app_service(void)
{
    char p[MAXPATH + 32], step[32] = "";
    int pfs = 0;   /* 0=ok 1=missing 2=safe 3=stuck */

    conf_load();
    log_section("boot", "service 阶段启动");

    if (!log_is_current()) {
        log_reset_all();
        log_msg("I", "boot", "清理上一轮日志（post-fs-data 未执行）");
    }
    snprintf(p, sizeof p, "%s/hb", g_run); unlink(p);
    snprintf(p, sizeof p, "%s/sensor", g_run); unlink(p);

    if (!phase_fresh()) {
        pfs = 1;
    } else if (phase_step(step, sizeof step) == 0) {
        if (!strcmp(step, "safe-mode")) pfs = 2;
        else if (strcmp(step, "done")) pfs = 3;
    }
    if (pfs == 2) log_msg("W", "boot", "post-fs-data 按安全模式跳过挂载（连续开机未完成），本次不重建");
    else if (pfs == 1) log_msg("W", "boot", "post-fs-data 本次开机未正常执行（missing）：配置改写可能未落地");
    else if (pfs == 3) log_msg("W", "boot", "post-fs-data 未完成（停在 %s），走重建 + 补挂兜底", step);

    long ovn = ovr_count();
    if (pfs == 3 || (ovn == 0 && !g_c.overrides_off && pfs != 2)) {
        if (ovn == 0 && pfs != 3) log_msg("W", "boot", "覆盖层产物为 0，走重建 + 补挂兜底");
        umount_overrides(0);
        build_overrides();
        mount_overrides();
    } else if (pfs != 2) {
        const char *why = "";
        int hit = 0, all = 0;
        int st = overrides_state(&why, &hit, &all);
        if (st == 1) {
            log_msg("W", "boot", "覆盖层只挂上一部分（%d/%d，%s），补挂", hit, all, why);
            mount_overrides();
        } else if (st != 0) {
            log_msg("I", "boot", "覆盖层未生效（%s），补充挂载", why);
            mount_overrides();
        }
    }

    /* 状态恢复：与 sd_apply_state 一致 */
    zones_scan();
    if (!strcmp(g_c.temp_mode, "static")) shell_emul(shell_target());
    else if (!strcmp(g_c.temp_mode, "charge")) charge_tick();
    if (g_c.core_temp >= 20) spoof_apply(SC_CORE, g_c.core_temp, 0);
    if (g_c.noncore_temp >= 20) spoof_apply(SC_NONCORE, g_c.noncore_temp, 0);
    batt_sp_guard();
    screen_tick();
    screen_tick();
    scr_tick();
    sync_desc();
    log_msg("I", "boot", "状态恢复: temp=%s core=%d noncore=%d hz=%s",
            g_c.temp_mode, g_c.core_temp, g_c.noncore_temp, g_c.hz);

    if (getenv("SD_NO_DAEMON")) {
        /* 测试或手动编排：不拉起守护 */
    } else if (daemon_pid() > 0) {
        log_msg("I", "boot", "守护已在运行，跳过");
    } else if (daemon_launch()) {
        log_msg("I", "boot", "守护已拉起 pid=%ld", daemon_pid());
    } else {
        /* 开机头几十秒系统极忙，daemon 有时要 20 秒才被调度到 */
        sleep(8);
        if (daemon_pid() > 0) log_msg("I", "boot", "守护延迟拉起 pid=%ld", daemon_pid());
        else log_msg("W", "boot", "守护拉起失败，请查看日志");
    }

    for (int i = 0; i < 60 && !boot_completed(); i++) sleep(1);
    if (!boot_completed()) {
        log_msg("W", "boot", "boot_completed 未在 60s 内就绪，退出");
        return 0;
    }
    snprintf(p, sizeof p, "%s/boot.count", g_data);
    write_str(p, "0\n");
    return 0;
}

