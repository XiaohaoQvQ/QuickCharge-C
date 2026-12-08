#include "qcmon.h"

/* ---------------------------------------------------------------- install */

/* 安装期描述：守护还没起，写「请重启」而不是「运行中」 */
void desc_set(const char *want)
{
    if (!g_moddir[0]) return;
    char prop[MAXPATH + 32];
    snprintf(prop, sizeof prop, "%s/module.prop", g_moddir);
    if (access(prop, F_OK) != 0) return;

    FILE *f = fopen(prop, "r");
    if (!f) return;
    char line[MAXLINE], buf[8192];
    size_t o = 0;
    int seen = 0;
    while (fgets(line, sizeof line, f)) {
        if (!strncmp(line, "description=", 12)) {
            o += snprintf(buf + o, sizeof buf - o, "description=%s\n", want);
            seen = 1;
        } else {
            size_t l = strlen(line);
            if (o + l < sizeof buf) { memcpy(buf + o, line, l); o += l; }
        }
        if (o >= sizeof buf - MAXLINE) break;
    }
    fclose(f);
    if (!seen) o += snprintf(buf + o, sizeof buf - o, "description=%s\n", want);
    buf[o] = 0;

    char tmp[MAXPATH + 48];
    snprintf(tmp, sizeof tmp, "%s.t.%d", prop, (int)getpid());
    if (write_str(tmp, buf) < 0) return;
    if (rename(tmp, prop) < 0) unlink(tmp);
}

#define QC_QQ_URL "https://qun.qq.com/universal-share/share?ac=1&authKey=sxretTuuUbT6DSq6WUsRcAhqpzEtEmLdUgjcJW5EFkih769NPI7mFOtBWBsiLb56&busi_data=eyJncm91cENvZGUiOiIxMDAzNDgxNjYwIiwidG9rZW4iOiJnaGZRMVVNSCtOZFNyWUV4cEk2bU9Jd05neVpwUmVkOTIxV3VpcVRwS2Iram1rNC81TmtnNUJ3MjRxYm9JcGJEIiwidWluIjoiMjExMTgzNTIyMCJ9&data=Gr9CwynFwy41T0Lgv3epv7_E3bgXVe1lKsqwWOnF338a3I7veanebrcFNu2aJI8_5AZAHr7NXTdhgkf2iFtq-g&svctype=4&tempid=h5_group_info"

int app_install(void)
{
    char p[MAXPATH + 32];

    printf("*******************************\n");
    printf("  Quick Charge  v%s\n", VER);
    printf("  by Xiaohao\n");
    printf("*******************************\n");

    char mfr[64] = "", model[96] = "", pm[64] = "", soc[32] = "", rel[32] = "";
    getprop_v("ro.product.odm.manufacturer", mfr, sizeof mfr);
    if (!mfr[0]) getprop_v("ro.product.vendor.manufacturer", mfr, sizeof mfr);
    if (!mfr[0]) getprop_v("ro.product.manufacturer", mfr, sizeof mfr);
    getprop_v("ro.vendor.oplus.market.name", model, sizeof model);
    getprop_v("ro.product.model", pm, sizeof pm);
    getprop_v("ro.soc.model", soc, sizeof soc);
    getprop_v("ro.build.version.release", rel, sizeof rel);
    for (char *q = soc; *q; q++) *q = (char)toupper((unsigned char)*q);

    printf("- 机型  %s (%s) · %s · Android %s\n",
           model[0] ? model : "未知", pm[0] ? pm : "?", soc[0] ? soc : "未知",
           rel[0] ? rel : "?");

    if (!strcasestr(mfr, "oppo") && !strcasestr(mfr, "oneplus") &&
        !strcasestr(mfr, "realme")) {
        printf("! 仅支持 OPPO / 一加 / realme（ColorOS / RealmeUI）\n");
        printf("! 当前厂商: %s\n", mfr[0] ? mfr : "未知");
        printf("! 不支持的机型，已中止安装\n");
        return 1;
    }

    {
        static const char *need[] = { "mount", "umount", "sed", "awk", NULL };
        for (int i = 0; need[i]; i++) {
            char c[96];
            snprintf(c, sizeof c, "command -v %s >/dev/null 2>&1", need[i]);
            if (system(c) != 0) {
                printf("! 缺少 %s，中止安装\n", need[i]);
                return 1;
            }
        }
    }

    printf("- 扫描温控 / 充电配置…\n");
    conf_load();
    mkdir_p(g_data);
    snprintf(p, sizeof p, "%s/need_reboot", g_data);
    {
        char b[32];
        snprintf(b, sizeof b, "%ld", (long)time(NULL));
        if (write_str(p, b) < 0) write_str(p, "1");
    }

    zones_scan();
    umount_overrides(0);
    unlink(g_built);
    build_overrides();

    long ovn = ovr_count();
    long nmn = 0;
    const char *nmtag = "";
    int rc = 2;

    if (nm_active()) {
        rc = nm_mirror();
        if (rc != 2) {
            nmn = count_lines(g_nm_list);
            nmtag = "NoMount";
        } else if (ovn > 0) {
            printf("! NoMount 写入失败，重启后改用 bind mount\n");
        }
    } else if (mm_dir()) {
        rc = nm_mirror();
        if (rc != 2) {
            nmn = count_lines(g_nm_list);
            nmtag = mm_name();
        } else if (ovn > 0) {
            printf("! %s 写入失败，重启后改用 bind mount\n", mm_name());
        }
    }

    /* 默认值：只补缺，不覆盖用户已有配置 */
    {
        static const char *DEFS[] = {
            "temp_mode=charge", "shell_temp=30", "core_temp=off", "noncore_temp=off",
            "chg_unlock=0", "cool_unlock=1", "curve_offset=120", "hz=off",
            "power_scale=100", "cells_mode=auto", "off_manual=0", "overrides_off=0",
            "overrides_manual=0", "log_level=2", "tick=15", NULL
        };
        mkdir_p(g_data);
        if (access(g_state, F_OK) != 0) write_str(g_state, "");
        for (int i = 0; DEFS[i]; i++) {
            char k[48], v[64];
            const char *eq = strchr(DEFS[i], '=');
            size_t kl = eq ? (size_t)(eq - DEFS[i]) : strlen(DEFS[i]);
            if (kl >= sizeof k) continue;
            memcpy(k, DEFS[i], kl);
            k[kl] = 0;
            snprintf(v, sizeof v, "%s", eq ? eq + 1 : "");
            if (conf_key(k, NULL, 0) < 0) state_set(k, v);
        }
    }

    /* defrev 迁移：每一档都保留，老用户升级不能掉配置 */
    {
        char dv[16] = "";
        int defrev = 3, defrev0 = 3, fresh = 0;
        if (conf_key("defrev", dv, sizeof dv) == 0) {
            defrev = atoi(dv);
            if (defrev < 0) defrev = 3;
            defrev0 = defrev;
        } else {
            state_set("defrev", "3");
            defrev = 3;
            fresh = 1;
        }

        if (defrev < 2) {
            char sv[16] = "";
            if (conf_key("shell_temp", sv, sizeof sv) == 0 && !strcmp(sv, "0")) {
                state_set("shell_temp", "30");
                printf("- 基础温度接到 30℃（温度墙参数已在新模型里取消）\n");
            }
            state_set("defrev", "2");
        }
        if (defrev < 3) {
            char m[16] = "", om[16] = "";
            conf_key("temp_mode", m, sizeof m);
            conf_key("off_manual", om, sizeof om);
            if ((!m[0] || !strcmp(m, "off")) && (!om[0] || !strcmp(om, "0"))) {
                state_set("temp_mode", "charge");
                printf("- 默认改为「仅充电」自动生效，插电即改写、拔电即还原\n");
            }
            state_set("defrev", "3");
        }
        if (defrev < 4) {
            static const char *OLD[] = { "aggr", "wall", "fast_cap", "sentinel_limit",
                                         "battery_limit", "curr_max", "curr_edge",
                                         "cool_guard", NULL };
            for (int i = 0; OLD[i]; i++) conf_del_key(OLD[i]);

            char man[8] = "";
            conf_key("shell_temp_manual", man, sizeof man);
            if (strcmp(man, "1")) {
                char sv[16] = "";
                if (conf_key("shell_temp", sv, sizeof sv) == 0) {
                    long sh = strtol(sv, NULL, 10);
                    if (sh > 33 || sh <= 0) state_set("shell_temp", "30");
                }
            }
            state_set("defrev", "4");
        }
        if (defrev < 6) {
            char man[8] = "", sv[16] = "";
            conf_key("shell_temp_manual", man, sizeof man);
            conf_key("shell_temp", sv, sizeof sv);
            if (strcmp(man, "1")) {
                if (!strcmp(sv, "25") && defrev0 <= 3) {
                    state_set("shell_temp", "30");
                    printf("- 伪装温度 25℃ → 30℃（避开低温限流；想回退: qcmon base 25）\n");
                } else if (!fresh) {
                    printf("- 若升级后感觉比以前慢，可试 base 32（更暖更容易满速，但机身更热）\n");
                }
            }
            char oo[8] = "", om[8] = "";
            conf_key("overrides_off", oo, sizeof oo);
            conf_key("overrides_manual", om, sizeof om);
            if (!strcmp(oo, "1") && strcmp(om, "1")) {
                state_set("overrides_off", "0");
                printf("- 旧版「关闭配置改写」当时未生效，本版按开启处理\n");
                printf("  确实要关闭: qcmon overrides off\n");
            }
            state_set("defrev", "6");
        }

        char m[16] = "";
        if (conf_key("temp_mode", m, sizeof m) == 0 && !strcmp(m, "dyn")) {
            state_set("temp_mode", "static");
            printf("- 旧 dyn 模式已并入 static\n");
        }
    }
    conf_load();

    /* 二进制权限；从 C 版刷回 shell 版时旧 bin 会残留，顺手清掉 */
    {
        char bin[MAXPATH + 32];
        snprintf(bin, sizeof bin, "%s/bin/qcmon", g_moddir);
        if (access(bin, F_OK) == 0) chmod(bin, 0755);
        char ch[16] = "";
        if (prop_key("channel", ch, sizeof ch) == 0 && strcmp(ch, "c")) {
            snprintf(bin, sizeof bin, "%s/bin", g_moddir);
            rm_rf(bin);
        }
    }

    snprintf(p, sizeof p, "%s/moddir", g_data);
    write_str(p, g_moddir);

    /* 描述与摘要 */
    {
        char desc[320], gear[64];
        if (!strcmp(g_c.temp_mode, "charge")) snprintf(gear, sizeof gear, "温度伪装 %d℃（仅充电）", g_c.shell_temp);
        else if (!strcmp(g_c.temp_mode, "static")) snprintf(gear, sizeof gear, "温度伪装 %d℃", g_c.shell_temp);
        else snprintf(gear, sizeof gear, "温度伪装关闭");

        long conf_n = nmn > 0 ? nmn : ovn;
        if (g_c.overrides_off) snprintf(desc, sizeof desc, "❌ 请重启 · 重启后开始工作 · %s · 配置改写已关闭", gear);
        else snprintf(desc, sizeof desc, "❌ 请重启 · 重启后开始工作 · %s · 配置 %ld 项", gear, conf_n);
        desc_set(desc);
    }

    if (g_c.overrides_off) {
        printf("- 配置改写已关闭（qcmon overrides on 可恢复）· 温度伪装照常生效\n");
    } else if (ovn == 0) {
        printf("- 无可改写配置 · 运行期温度伪装照常生效\n");
    } else if (nmn > 0) {
        printf("- 覆盖  %ld 个配置 · %s 接管 %ld 个\n", ovn, nmtag, nmn);
    } else {
        printf("- 覆盖  %ld 个配置（bind mount）\n", ovn);
    }

    printf("- 温控  %s\n",
           !strcmp(g_c.temp_mode, "charge") ? "仅充电时改写 · 重启后自动启动" :
           !strcmp(g_c.temp_mode, "static") ? "全场景改写 · 重启后自动启动" :
           "已关闭 · 可在面板打开");
    printf("- 反馈  QQ 群（浏览器自动打开）\n");
    printf("- 完成，重启后生效\n");

    log_msg("I", "install", "QQ群 %s", QC_QQ_URL);

    if (system("command -v am >/dev/null 2>&1") == 0)
        if (system("am start -a android.intent.action.VIEW -d '" QC_QQ_URL "' >/dev/null 2>&1 &") < 0) { }
    return 0;
}

/* -------------------------------------------------------------- uninstall */

int app_uninstall(void)
{
    char p[MAXPATH + 32];

    /* 模块目录：优先 $DATA/moddir（安装时落的），再退 argv/环境 */
    snprintf(p, sizeof p, "%s/moddir", g_data);
    {
        char d[MAXPATH] = "";
        if (read_line(p, d, sizeof d) == 0 && d[0] && !g_moddir[0])
            snprintf(g_moddir, sizeof g_moddir, "%s", d);
    }

    daemon_stop();
    umount_module_mounts();
    umount_overrides(0);

    /* 温区：先清 emul_temp，再把被 bind 的 temp 卸掉 */
    zones_scan();
    for (int i = 0; i < g_zn; i++) {
        char e[MAXPATH + 16];
        snprintf(e, sizeof e, "%s/emul_temp", g_z[i].path);
        if (access(e, F_OK) == 0) write_str(e, "0\n");
        snprintf(e, sizeof e, "%s/temp", g_z[i].path);
        umount2(e, MNT_DETACH);
    }

    /* 守护已死，票权只能这里撤 */
    uf_recover();

    /* 伪装目录 */
    if (g_spoof_dir[0] && access(g_spoof_dir, F_OK) == 0) {
        DIR *d = opendir(g_spoof_dir);
        if (d) {
            struct dirent *de;
            while ((de = readdir(d))) {
                if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..")) continue;
                char q[MAXPATH + 96];
                snprintf(q, sizeof q, "%s/%s", g_spoof_dir, de->d_name);
                unlink(q);
            }
            closedir(d);
        }
        rmdir(g_spoof_dir);
    }

    /* shell-temp 全 0：按现有格式写。名称格式的机型上写通道号会被驱动忽略，
     * 伪装值会留到驱动下次重算（审计报告第 16 条）。 */
    if (access(g_shellproc, F_OK) == 0) {
        char first[128] = "";
        FILE *rf = fopen(g_shellproc, "r");
        if (rf) { if (!fgets(first, sizeof first, rf)) first[0] = 0; fclose(rf); }
        FILE *f = fopen(g_shellproc, "w");
        if (f) {
            if (strchr(first, ':')) {
                /* shell_front:1234 → shell_front:0，保留通道名 */
                char *p = first;
                while (*p) {
                    char *e = strchr(p, '\n');
                    if (e) *e = 0;
                    char *c = strchr(p, ':');
                    if (c) { *c = 0; if (*p) fprintf(f, "%s:0\n", p); }
                    else if (*p && !strpbrk(p, " \t")) fprintf(f, "%s:0\n", p);
                    if (!e) break;
                    p = e + 1;
                }
            } else if (first[0] && !strpbrk(first, " \t")) {
                fprintf(f, "0\n");
            } else {
                for (int i = 0; i <= 9; i++) fprintf(f, "%d 0\n", i);
            }
            fclose(f);
        }
    }

    /* NoMount 规则还活在内核里，必须让它 reload */
    if (nm_active()) nm_reload();

    /* 刷新率 / 帧率 / horae */
    {
        char pv[32] = "", mv[32] = "", mcfr[32] = "";
        conf_key("hz_prev_peak", pv, sizeof pv);
        conf_key("hz_prev_min", mv, sizeof mv);
        conf_key("hz_prev_mcfr", mcfr, sizeof mcfr);

        char c[256];
        if (pv[0] && strcmp(pv, "null")) {
            snprintf(c, sizeof c, "settings put system peak_refresh_rate %s 2>/dev/null", pv);
            if (system(c) < 0) { }
        } else if (system("settings delete system peak_refresh_rate 2>/dev/null") < 0) { }

        if (mv[0] && strcmp(mv, "null")) {
            snprintf(c, sizeof c, "settings put system min_refresh_rate %s 2>/dev/null", mv);
            if (system(c) < 0) { }
        } else if (system("settings delete system min_refresh_rate 2>/dev/null") < 0) { }

        if (mcfr[0] && strcmp(mcfr, "none")) {
            snprintf(c, sizeof c, "settings put secure match_content_frame_rate %s 2>/dev/null", mcfr);
            if (system(c) < 0) { }
            snprintf(c, sizeof c, "cmd display set-match-content-frame-rate-policy %s >/dev/null 2>&1", mcfr);
            if (system(c) < 0) { }
        } else if (system("settings put secure match_content_frame_rate 2 2>/dev/null") < 0) { }

        char hv[8] = "";
        if (conf_key("horae", hv, sizeof hv) == 0 && !strcmp(hv, "0")) {
            if (system("setprop persist.sys.horae.enable 1 2>/dev/null") < 0) { }
            if (system("start horae 2>/dev/null") < 0) { }
        }
    }

    /* 亮屏降流 / 阶梯解锁：只把仍是我们写的值还原回去 */
    cool_restore();
    unlock_restore();

    /* 功率助推：助推期间 scr 让位、不生成 scr.orig，boost.orig 常常是 FCC 的唯一原值记录 */
    if (f_exists(g_boost_tgt) || f_exists(g_boost_orig)) boost_reset();

    /* 屏幕状态参数先归零，再按 scr.orig 还原被回写过的节点 */
    {
        static const char *IG[] = {
            "/sys/module/oplus_chg/parameters/ignore_screen_state",
            "/sys/module/oplus_chg_v2/parameters/ignore_screen_state",
            "/sys/module/oplus_charge/parameters/ignore_screen_state",
            "/sys/module/oplus_chg/parameters/chg_ignore_screen_state", NULL
        };
        for (int i = 0; IG[i]; i++) {
            char q[MAXPATH];
            rp(IG[i], q, sizeof q);
            if (access(q, F_OK) == 0) write_str(q, "0\n");
        }
    }
    scr_release();

    /* 最后删数据目录 */
    rm_rf(g_data);
    return 0;
}

