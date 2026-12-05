#include "qcmon.h"

/* ------------------------------------------------------------------ 高刷 */

int cmd_capture(const char *cmd, char *out, size_t n)
{
    out[0] = 0;
    FILE *p = popen(cmd, "r");
    if (!p) return -1;
    size_t o = 0;
    int ch;
    while ((ch = fgetc(p)) != EOF && o < n - 1) out[o++] = (char)ch;
    out[o] = 0;
    pclose(p);
    return out[0] ? 0 : -1;
}

int hz_want(void)
{
    if (!strcmp(g_c.hz, "off") || !g_c.hz[0]) return 0;
    for (const char *p = g_c.hz; *p; p++)
        if (*p < '0' || *p > '9') return 0;
    int v = atoi(g_c.hz);
    return v > 0 ? v : 0;
}

int hz_read_pair(int *peak, int *mn)
{
    char out[8192];
    *peak = -1;
    *mn = -1;
    if (cmd_capture("settings list system 2>/dev/null", out, sizeof out) < 0) return -1;
    char *p = out;
    while (*p) {
        char *nl = strchr(p, '\n');
        size_t len = nl ? (size_t)(nl - p) : strlen(p);
        if (len > 17 && !strncmp(p, "peak_refresh_rate=", 18)) *peak = atoi(p + 18);
        else if (len > 16 && !strncmp(p, "min_refresh_rate=", 17)) *mn = atoi(p + 17);
        if (!nl) break;
        p = nl + 1;
    }
    return 0;
}

int hz_lowpower(void)
{
    char out[64];
    if (cmd_capture("settings get global low_power 2>/dev/null", out, sizeof out) < 0) return 0;
    return atoi(out) == 1;
}

void hz_mcfr_on(void)
{
    if (!g_c.hz_prev_mcfr[0]) {
        char out[64] = "";
        cmd_capture("settings get secure match_content_frame_rate 2>/dev/null", out, sizeof out);
        char *e = out + strlen(out);
        while (e > out && (e[-1] == '\n' || e[-1] == '\r' || e[-1] == ' ')) *--e = 0;
        if (!out[0]) snprintf(out, sizeof out, "none");
        snprintf(g_c.hz_prev_mcfr, sizeof g_c.hz_prev_mcfr, "%s", out);
        state_set("hz_prev_mcfr", g_c.hz_prev_mcfr);
    }
    if (system("settings put secure match_content_frame_rate 1 2>/dev/null") < 0) { /* 无 settings 命令 */ }
    if (system("cmd display set-match-content-frame-rate-policy 1 >/dev/null 2>&1") < 0) { /* 无 cmd 命令 */ }
}

/* 返回：0 无需处理 / 1 已补写 / 2 被拒绝 / 3 省电模式接管 */
int hz_guard(void)
{
    if (!g_c.hz_hard) return 0;
    int v = hz_want();
    if (!v) return 0;

    int peak = -1, mn = -1;
    hz_read_pair(&peak, &mn);
    if (peak == v && mn == v) { g_hz_bad = 0; return 0; }
    if (hz_lowpower()) { g_hz_bad = 0; return 3; }
    if (g_hz_bad >= 3) return 2;

    char c[256];
    snprintf(c, sizeof c, "settings put system peak_refresh_rate %d 2>/dev/null", v);
    if (system(c) < 0) { /* settings 不存在时忽略 */ }
    snprintf(c, sizeof c, "settings put system min_refresh_rate %d 2>/dev/null", v);
    if (system(c) < 0) { /* settings 不存在时忽略 */ }
    hz_mcfr_on();

    hz_read_pair(&peak, &mn);
    if (peak == v) { g_hz_bad = 0; return 1; }
    g_hz_bad++;
    return 2;
}

/* ---------------- 刷新率 ---------------- */

void hz_apply_settings(int v)
{
    char c[256];
    snprintf(c, sizeof c, "settings put system peak_refresh_rate %d 2>/dev/null", v);
    if (system(c) < 0) { /* settings 不存在 */ }
    snprintf(c, sizeof c, "settings put system min_refresh_rate %d 2>/dev/null", v);
    if (system(c) < 0) { /* settings 不存在 */ }
}

/* 系统会在开机/切换省电模式时把 peak/min 重置回默认值，只写一次不够。
 * 与 shell 的 sd_hz_boot 对齐：目标没变就不动，变了补写并留痕。 */
void hz_boot(void)
{
    if (!g_c.hz[0] || !strcmp(g_c.hz, "off")) return;
    char *e = NULL;
    long want = strtol(g_c.hz, &e, 10);
    if (e == g_c.hz || *e || want < 60 || want > 185) return;

    char cur[64] = "";
    if (cmd_capture("settings get system peak_refresh_rate 2>/dev/null", cur, sizeof cur) < 0)
        return;
    char *q = cur;
    while (*q == ' ' || *q == '\n' || *q == '\r') q++;
    if (atoi(q) == (int)want) {
        if (g_c.hz_hard) hz_mcfr_on();
        return;
    }
    hz_apply_settings((int)want);
    if (g_c.hz_hard) hz_mcfr_on();
    log_msg("I", "boot", "刷新率被系统重置，已补写 %ldHz", want);
}

void hz_clear_settings(void)
{
    if (system("settings delete system peak_refresh_rate 2>/dev/null") < 0) { }
    if (system("settings delete system min_refresh_rate 2>/dev/null") < 0) { }
}

int set_hz(const char *v, const char *mode)
{
    int hard = (mode && !strcmp(mode, "hard"));
    if (!v || !*v) v = "off";

    if (!strcmp(v, "off")) {
        state_set("hz", "off");
        state_set("hz_hard", "0");
        conf_load();
        hz_clear_settings();
        if (system("settings delete secure match_content_frame_rate 2>/dev/null") < 0) { }
        if (system("cmd display set-match-content-frame-rate-policy 2 >/dev/null 2>&1") < 0) { }
        printf("刷新率 -> 交回系统\n");
        return 0;
    }

    char *e = NULL;
    long t = strtol(v, &e, 10);
    if (!e || *e || t < 60 || t > 185) {
        printf("刷新率需为 60~185 的整数，或 off\n");
        return 1;
    }
    state_set("hz", v);
    state_set("hz_hard", hard ? "1" : "0");
    conf_load();
    hz_apply_settings((int)t);
    if (hard) hz_mcfr_on();

    int peak = -1, mn = -1;
    hz_read_pair(&peak, &mn);
    if (peak == (int)t) {
        printf("刷新率 -> %ldHz%s\n", t, hard ? "（锁定，定时补写）" : "");
        return 0;
    }
    state_set("hz_hard", "0");
    conf_load();
    printf("写入失败：系统拒绝修改刷新率（可能不支持该档位）\n");
    return 1;
}

int set_hzguard(const char *v)
{
    if (!v || !*v) v = "on";
    if (!strcmp(v, "on") || !strcmp(v, "hard") || !strcmp(v, "1")) {
        int w = hz_want();
        if (!w) { printf("先选一个刷新率档位\n"); return 1; }
        state_set("hz_hard", "1");
        conf_load();
        hz_apply_settings(w);
        hz_mcfr_on();
        int peak = -1, mn = -1;
        hz_read_pair(&peak, &mn);
        if (peak != w) {
            state_set("hz_hard", "0");
            conf_load();
            printf("写入失败：系统拒绝修改刷新率\n");
            return 1;
        }
        printf("强制锁定已开启（%dHz）\n", w);
        return 0;
    }
    if (!strcmp(v, "off") || !strcmp(v, "soft") || !strcmp(v, "0")) {
        state_set("hz_hard", "0");
        conf_load();
        if (system("settings put secure match_content_frame_rate 2 2>/dev/null") < 0) { }
        if (system("cmd display set-match-content-frame-rate-policy 2 >/dev/null 2>&1") < 0) { }
        printf("强制锁定已关闭，交回系统策略\n");
        return 0;
    }
    printf("用法: hzguard on|off\n");
    return 1;
}

