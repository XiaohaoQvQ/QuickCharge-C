#include "qcmon.h"

/* ------------------------------------------------------------------ 伪装补齐 */

/* action.sh 在自己域里读不到温区时会把请求写进 spoof.pending，等守护补齐 */
void spoof_pending(void)
{
    if (access(g_spoof_flag, F_OK) != 0) return;
    int n = 0;
    char b[32];
    if (read_line(g_spoof_flag, b, sizeof b) == 0) n = atoi(b);

    int ok = 1;
    if (g_c.core_temp >= 20) { if (spoof_apply(SC_CORE, g_c.core_temp, 1) < 0) ok = 0; }
    if (g_c.noncore_temp >= 20) { if (spoof_apply(SC_NONCORE, g_c.noncore_temp, 1) < 0) ok = 0; }

    if (ok) {
        unlink(g_spoof_flag);
        log_msg("I", "thermal", "守护补齐伪装请求（core=%d noncore=%d）",
                g_c.core_temp >= 20 ? g_c.core_temp : 0,
                g_c.noncore_temp >= 20 ? g_c.noncore_temp : 0);
    } else if (n >= 8) {
        unlink(g_spoof_flag);
        log_msg("W", "thermal", "伪装请求连续 8 次无法落地，已放弃");
    } else {
        snprintf(b, sizeof b, "%d\n", n + 1);
        write_str(g_spoof_flag, b);
    }
}

/* ------------------------------------------------------------------ 锁 */

char g_lock[340];

void lock_acquire(void)
{
    snprintf(g_lock, sizeof g_lock, "%s/daemon.lock", g_run);
    if (mkdir(g_lock, 0755) < 0) {
        if (errno != EEXIST) return;
        char p[400], b[32] = "";
        snprintf(p, sizeof p, "%s/pid", g_lock);
        if (read_line(p, b, sizeof b) == 0) {
            int pid = atoi(b);
            if (pid > 1 && pid != (int)getpid() && kill(pid, 0) == 0) {
                fprintf(stderr, "qcmon: 已有实例 pid=%d\n", pid);
                exit(0);
            }
        }
        char q[400];
        snprintf(q, sizeof q, "%s/pid", g_lock);
        unlink(q);
        rmdir(g_lock);
        if (mkdir(g_lock, 0755) < 0) return;
    }
    char p[400], b[32];
    snprintf(p, sizeof p, "%s/pid", g_lock);
    snprintf(b, sizeof b, "%d\n", (int)getpid());
    write_str(p, b);
    snprintf(p, sizeof p, "%s/daemon.pid", g_run);
    write_str(p, b);
}

void lock_release(void)
{
    if (!g_lock[0]) return;
    char p[400];
    snprintf(p, sizeof p, "%s/pid", g_lock);
    unlink(p);
    if (rmdir(g_lock) < 0) { /* 目录里有别的东西就留着 */ }
    snprintf(p, sizeof p, "%s/daemon.pid", g_run);
    unlink(p);
}

/* ------------------------------------------------------------------ 恢复 */

void restore_all(void)
{
    /* 守护退出前先交还票权，否则驱动会停在「被接管」状态，拔插线才恢复 */
    if (access(g_uf_lease, F_OK) == 0) uf_release("守护退出");

    spoof_clear();
    shell_emul(0);
    scr_release();
    unlock_restore();
    g_batt_sp_on = 0;
    log_msg("I", "daemon", "收到退出信号，伪装/屏幕/阶梯状态已还原");
}

/* ------------------------------------------------------------------ 主循环 */

void paths_init(void)
{
    rp("/sys/class/power_supply", g_ps, sizeof g_ps);
    rp("/sys/class/thermal", g_therm, sizeof g_therm);

    /* 允许像 shell 版那样用 SD_ZONE_GLOB 指定温区，路径仍按 g_sys 加前缀 */
    const char *zg = getenv("SD_ZONE_GLOB");
    if (zg && *zg) {
        char tmp[MAXPATH];
        snprintf(tmp, sizeof tmp, "%s", zg);
        char *slash = strrchr(tmp, '/');
        if (slash) {
            *slash = 0;
            snprintf(g_therm, sizeof g_therm, "%s%s", g_sys, tmp);
            snprintf(g_zone_pref, sizeof g_zone_pref, "%s", slash + 1);
            char *star = strchr(g_zone_pref, '*');
            if (star) *star = 0;
        }
    }
    rp("/sys/class/graphics/fb0/blank", g_fb, sizeof g_fb);
    rp("/sys/class/oplus_chg/battery", g_oplus, sizeof g_oplus);
    rp("/proc/shell-temp", g_shellproc, sizeof g_shellproc);

    const char *bl = getenv("SD_BL");
    if (bl && *bl) snprintf(g_bl, sizeof g_bl, "%s", bl);
    else rp("/sys/class/backlight", g_bl, sizeof g_bl);

    const char *fb = getenv("SD_FB");
    if (fb && *fb) snprintf(g_fb, sizeof g_fb, "%s", fb);

    const char *sp = getenv("SD_SPOOF_DIR");
    if (sp && *sp) snprintf(g_spoof_dir, sizeof g_spoof_dir, "%s", sp);

    snprintf(g_state, sizeof g_state, "%s/state.conf", g_data);
    snprintf(g_log, sizeof g_log, "%s/log.txt", g_data);
    snprintf(g_log_old, sizeof g_log_old, "%s/log.old.txt", g_data);
    snprintf(g_run, sizeof g_run, "%s/run", g_data);
    snprintf(g_scr_orig, sizeof g_scr_orig, "%s/scr.orig", g_run);
    snprintf(g_scr_way, sizeof g_scr_way, "%s/scr.way", g_run);
    snprintf(g_scr_fail, sizeof g_scr_fail, "%s/scr.fail", g_run);
    snprintf(g_fcc_norm, sizeof g_fcc_norm, "%s/fcc.norm", g_run);
    snprintf(g_unlock_orig, sizeof g_unlock_orig, "%s/unlock.orig", g_run);
    snprintf(g_ovp_hold, sizeof g_ovp_hold, "%s/ovp.hold", g_run);
    snprintf(g_boost_tgt, sizeof g_boost_tgt, "%s/boost.tgt", g_run);
    snprintf(g_boost_best, sizeof g_boost_best, "%s/boost.best", g_run);
    snprintf(g_boost_pwr, sizeof g_boost_pwr, "%s/boost.pwr", g_run);
    snprintf(g_boost_lock, sizeof g_boost_lock, "%s/boost.lock", g_run);
    snprintf(g_boost_orig, sizeof g_boost_orig, "%s/boost.orig", g_run);
    snprintf(g_boost_try, sizeof g_boost_try, "%s/boost.try", g_run);
    snprintf(g_spoof_flag, sizeof g_spoof_flag, "%s/spoof.pending", g_run);
    snprintf(g_sensor, sizeof g_sensor, "%s/sensor", g_run);
    snprintf(g_hb, sizeof g_hb, "%s/hb", g_run);

    /* oplus_chg/battery 的同级 usb 目录，ColorOS 16 上电压/限流只在这里 */
    snprintf(g_oplus_usb, sizeof g_oplus_usb, "%s", g_oplus);
    char *slash = strrchr(g_oplus_usb, '/');
    if (slash) snprintf(slash, sizeof g_oplus_usb - (size_t)(slash - g_oplus_usb), "/usb");

    const char *vo = getenv("SD_VOTABLE");
    if (vo && *vo) snprintf(g_votable, sizeof g_votable, "%s", vo);
    else rp("/proc/oplus-votable", g_votable, sizeof g_votable);
    const char *mm = getenv("SD_MMS");
    if (mm && *mm) snprintf(g_mms, sizeof g_mms, "%s", mm);
    else rp("/sys/class/oplus_mms", g_mms, sizeof g_mms);

    snprintf(g_uf_lease, sizeof g_uf_lease, "%s/ufcs.lease", g_run);
    snprintf(g_uf_hold, sizeof g_uf_hold, "%s/ufcs.hold", g_run);
    snprintf(g_uf_cool, sizeof g_uf_cool, "%s/ufcs.cool", g_run);
    snprintf(g_uf_soft, sizeof g_uf_soft, "%s/ufcs.soft", g_run);
    snprintf(g_uf_state_f, sizeof g_uf_state_f, "%s/ufcs.state", g_run);

    /* $MODDIR/files 可写就用它（模块更新时随包替换），否则退到 /data 下 */
    snprintf(g_overrides, sizeof g_overrides, "%s/files", g_moddir);
    mkdir_p(g_overrides);
    char wt[MAXPATH + 40];
    snprintf(wt, sizeof wt, "%s/.wtest", g_overrides);
    if (mkdir(wt, 0755) != 0) {
        snprintf(g_overrides, sizeof g_overrides, "%s/overrides", g_data);
        mkdir_p(g_overrides);
    } else {
        rmdir(wt);
    }

    snprintf(g_backup, sizeof g_backup, "%s/backup", g_data);
    mkdir_p(g_backup);
    snprintf(g_mounts, sizeof g_mounts, "%s/mounts.list", g_data);
    snprintf(g_built, sizeof g_built, "%s/built.id", g_data);
    snprintf(g_nm_list, sizeof g_nm_list, "%s/nm.list", g_data);
    snprintf(g_nm_root, sizeof g_nm_root, "%s/system", g_moddir);
    snprintf(g_cool_orig, sizeof g_cool_orig, "%s/cool.orig", g_run);
    snprintf(g_cool_bad, sizeof g_cool_bad, "%s/cool.bad", g_run);
    snprintf(g_cool_wait, sizeof g_cool_wait, "%s/cool.wait", g_run);
}

/* core / noncore 伪装：shell 版也只在启动与配置变化时应用，不做每轮重贴。
 * 这里按"值变了才贴"，另加每 40 轮一次兜底重试（mount 被系统清掉时能自愈）。 */
void apply_core_nc(int force)
{
    int c = g_c.core_temp >= 20 ? g_c.core_temp : 0;
    int n = g_c.noncore_temp >= 20 ? g_c.noncore_temp : 0;

    if (c) {
        if (force || c != g_core_last) {
            spoof_apply(SC_CORE, c, 0);
            g_core_last = c;
        }
    } else {
        g_core_last = -1;
        if (g_spoof_ok[SC_CORE]) spoof_clear_scope(SC_CORE);
    }

    if (n) {
        if (force || n != g_nc_last) {
            spoof_apply(SC_NONCORE, n, 0);
            g_nc_last = n;
        }
    } else {
        g_nc_last = -1;
        if (g_spoof_ok[SC_NONCORE]) spoof_clear_scope(SC_NONCORE);
    }
}

/* 轮询间隔基本只看配置。3.1.12 及以前充电时一律压到 3s，为的是尽快把
 * cool_down 清零；现在 cool_down 只读，3 秒一次只剩耗电（每轮要把几十个
 * 温区读一遍），所以改回按配置走。
 * 例外：有伪装/接管在位时最多睡 10s —— 拔电、关开关要尽快还原，不能因为
 * 用户把 tick 设成 60 就干等一分钟。 */
int next_tick(void)
{
    int t = g_c.tick;
    if (t > 10 && (g_emul_ok == 1 || g_spoof_ok[SC_BATT] || g_spoof_ok[SC_CORE] ||
                   g_spoof_ok[SC_NONCORE] || scr_active() ||
                   access(g_unlock_orig, F_OK) == 0))
        t = 10;
    return t;
}

/* 一轮热路径。返回本轮该睡多久。 */
int loop_once(int *mode_changed)
{
    static char last_mode[16] = "";

    conf_load();
    g_tick_n++;

    if (!g_scanned || g_temp_fail >= 2 || g_tick_n % 40 == 0) zones_scan();
    screen_tick();
    /* 屏幕判定只影响日志与轮询间隔，不再决定是否解除降流；每轮守护启动记一次 */
    {
        static int scr_logged = 0;
        if (!scr_logged) {
            scr_logged = 1;
            if (g_bl_cnt > 0)
                log_msg("I", "daemon", "屏幕 判定=%s 节点数=%d",
                        g_screen_on ? "亮" : "灭", g_bl_cnt);
            else
                log_msg("I", "daemon", "屏幕 无亮度节点，按亮屏处理");
        }
    }

    /* 启动瞬间 sysfs 常常还没就绪，那一次 charge nodes=0 会被读成「永久没节点」。
     * 这里隔一阵重新数一次，数量变了才记一条 —— 缓存的是候选路径，不是空结果。
     * 周期与 shell 的 service.sh（cnt % 4）对齐：两边不同步时，排查同一个问题
     * 会看到 1 分钟和 5 分钟两种延迟，很容易误判成"版本不同"。 */
    if (g_tick_n % 4 == 1) {
        curr_prepare();
        int ex = curr_existing();
        if (g_curr_ex >= 0 && ex != g_curr_ex)
            log_msg("I", "env", "charge nodes=%d/%d（存在/候选，重新探测）", ex, g_curr_n);
        g_curr_ex = ex;
    }

    char st[32];
    batt_status(st, sizeof st);
    int charging = !strcmp(st, "Charging") || !strcmp(st, "Full");

    scr_tick();
    boost_tick();
    cool_tick();
    unlock_tick();
    chg_snapshot(charging);
    spoof_pending();
    batt_sp_guard();

    if (strcmp(g_c.temp_mode, last_mode)) {
        log_msg("I", "daemon", "温度模式: %s → %s",
                last_mode[0] ? last_mode : "<无>", g_c.temp_mode);
        snprintf(last_mode, sizeof last_mode, "%s", g_c.temp_mode);
        /* 换模式后壳温缓存必须作废，否则新值恰好等于旧值时不写 */
        shell_emul_reset();
        if (mode_changed) *mode_changed = 1;
    }

    if (!strcmp(g_c.temp_mode, "static")) {
        int out = shell_target();
        shell_emul(out);
        apply_core_nc(g_tick_n % 40 == 0);
    } else if (!strcmp(g_c.temp_mode, "charge")) {
        if (charging) {
            charge_tick();
            apply_core_nc(g_tick_n % 40 == 0);
        } else {
            shell_emul(0);
            if (g_batt_sp_on) batt_sp_off();
            if (g_spoof_ok[SC_CORE] || g_spoof_ok[SC_NONCORE]) {
                spoof_clear_scope(SC_CORE);
                spoof_clear_scope(SC_NONCORE);
                g_core_last = g_nc_last = -1;
            }
            int si = -1, sc = 0;
            if (pick_sentinel(&si, &sc) == 0) {
                const char *nm = strrchr(g_z[si].path, '/');
                snprintf(g_tl_zone, sizeof g_tl_zone, "%s", nm ? nm + 1 : g_z[si].path);
                int cur = 0;
                if (sentinel_temp(si, &cur) == 0) snprintf(g_tl_real, sizeof g_tl_real, "%d", cur);
            }
        }
    } else {
        /* off：什么都不接管，但遥测要有真实温度 */
        if (g_spoof_ok[SC_CORE] || g_spoof_ok[SC_NONCORE]) {
            spoof_clear_scope(SC_CORE);
            spoof_clear_scope(SC_NONCORE);
            g_core_last = g_nc_last = -1;
        }
        shell_emul(0);
        int si = -1, sc = 0;
        if (pick_sentinel(&si, &sc) == 0) {
            const char *nm = strrchr(g_z[si].path, '/');
            snprintf(g_tl_zone, sizeof g_tl_zone, "%s", nm ? nm + 1 : g_z[si].path);
            int cur = 0;
            if (sentinel_temp(si, &cur) == 0) snprintf(g_tl_real, sizeof g_tl_real, "%d", cur);
        }
    }

    hb_write();
    telemetry();

    /* 覆盖层兜底：开机没挂上、元模块规则晚到、中途被清过都在这里补 */
    if (g_tick_n % 8 == 1) mount_watch();

    switch (hz_guard()) {
        case 1:
            if (g_tick_n % 4 == 1) log_msg("I", "daemon", "刷新率被系统改回，已补写");
            break;
        case 2:
            if (g_tick_n % 40 == 0) log_msg("I", "daemon", "刷新率写入被拒绝，已暂停补写（厂商锁定显示策略）");
            break;
        case 3:
            if (g_tick_n % 40 == 0) log_msg("I", "daemon", "省电模式开启，刷新率交回系统管理");
            break;
        default:
            break;
    }

    return next_tick();
}

