#include "qcmon.h"

/* ------------------------------------------------------------------ 屏幕 */

/* 收集所有亮度节点，只扫一次。
 * 不能"取第一个存在的就完事"：PJD110 的 panel0-backlight/actual_brightness
 * 恒为 0，排在前面的节点一旦是这种，屏幕就永远判成灭屏。全部读到 0 才算灭屏。 */
void screen_scan(void)
{
    struct dirent *de;
    DIR *d;
    int n = 0;
    char p[MAXPATH];

    if (g_bl_cnt >= 0) return;
    if ((d = opendir(g_bl))) {
        while ((de = readdir(d)) && n < 16) {
            if (de->d_name[0] == '.') continue;
            snprintf(p, sizeof p, "%s/%s/actual_brightness", g_bl, de->d_name);
            if (access(p, F_OK) == 0) { snprintf(g_bl_list[n], MAXPATH, "%s", p); n++; }
        }
        rewinddir(d);
        while ((de = readdir(d)) && n < 16) {
            if (de->d_name[0] == '.') continue;
            snprintf(p, sizeof p, "%s/%s/brightness", g_bl, de->d_name);
            if (access(p, F_OK) == 0) { snprintf(g_bl_list[n], MAXPATH, "%s", p); n++; }
        }
        closedir(d);
    }
    /* /sys/class/backlight 是空的机型（亮度走 leds 或 panel 子节点），
     * 再试几个常见落点，否则整台机器判不出屏幕状态。 */
    if (n == 0) {
        static const char *rel[] = {
            "/sys/class/leds/lcd-backlight/actual_brightness",
            "/sys/class/leds/lcd-backlight/brightness",
            "/sys/class/leds/lcd/brightness",
            "/sys/class/backlight/panel0-backlight/brightness",
            NULL
        };
        char q[MAXPATH];
        for (int i = 0; rel[i] && n < 16; i++) {
            snprintf(q, sizeof q, "%s%s", g_sys, rel[i]);
            if (access(q, F_OK) == 0) { snprintf(g_bl_list[n], MAXPATH, "%s", q); n++; }
        }
    }
    g_bl_cnt = n;
}

int screen_sample(void)
{
    int i, v, max = -1;

    screen_scan();
    for (i = 0; i < g_bl_cnt; i++) {
        int x;
        if (read_int(g_bl_list[i], &x) != 0) continue;
        if (x > max) max = x;
    }
    if (max >= 0) return max > 0 ? 1 : 0;
    if (g_fb_blank >= 0 && g_fb[0]) {
        /* 路径已定位，但值必须每拍重读：以前直接返回缓存，只有 fb_blank 的机型
         * 第一次判暗之后就永远醒不过来。blank 文件里 0 才是亮。 */
        if (read_int(g_fb, &v) == 0) { g_fb_blank = v == 0 ? 1 : 0; return g_fb_blank; }
        return g_fb_blank;
    }
    {
        static const char *fb_rel[] = {
            "/sys/class/graphics/fb0/blank",
            "/sys/devices/virtual/graphics/fb0/blank",
            "/sys/graphics/fb0/blank",       /* 少数 ROM 真的没有 class 这一层 */
            NULL
        };
        char q[MAXPATH];
        for (int k = 0; fb_rel[k]; k++) {
            if (k == 0 && g_fb[0]) snprintf(q, sizeof q, "%s", g_fb);
            else snprintf(q, sizeof q, "%s%s", g_sys, fb_rel[k]);
            if (read_int(q, &v) == 0) { g_fb_blank = v == 0 ? 1 : 0; return g_fb_blank; }
        }
    }
    return -1;
}

/* 与 sd_screen_tick 一致：连续两次读到暗才算息屏，避免息屏瞬间的抖动 */
void screen_tick(void)
{
    int prev = g_screen_on;
    int on = screen_sample();
    if (on < 0) { g_screen_on = 1; g_screen_n = 0; }
    else if (on) { g_screen_on = 1; g_screen_n = 0; }
    else {
        g_screen_n++;
        if (g_screen_n >= 2) g_screen_on = 0;
    }
    /* 翻转记一条：延迟释放与轮询间隔都挂在屏幕状态上，出问题先看这一行 */
    if (prev != g_screen_on)
        log_msg("I", "screen", "%s（节点数=%d）", g_screen_on ? "亮屏" : "熄屏", g_bl_cnt);
}

/* ------------------------------------------------------------------ 遥测 */

/* 面板靠这个文件判断"守护在跑 + 真实温度"，缺了就只能实时读，会读到伪装值 */
void telemetry(void)
{
    char line[320];
    snprintf(line, sizeof line, "%d %s %s %s %s %s %d\n",
             up_ticks(),
             g_tl_real[0] ? g_tl_real : "-",
             g_tl_lim[0] ? g_tl_lim : "-",
             g_tl_zone[0] ? g_tl_zone : "-",
             g_tl_out[0] ? g_tl_out : "-",
             g_c.temp_mode[0] ? g_c.temp_mode : "off",
             g_emul_ok);
    write_str(g_sensor, line);
}

void hb_write(void)
{
    char b[64];
    snprintf(b, sizeof b, "%d %d\n", up_ticks(), (int)getpid());
    write_str(g_hb, b);
}

