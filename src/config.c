#include "qcmon.h"

/* ------------------------------------------------------------------ 配置 */

void conf_defaults(void)
{
    memset(&g_c, 0, sizeof g_c);
    snprintf(g_c.temp_mode, sizeof g_c.temp_mode, "off");
    snprintf(g_c.hz, sizeof g_c.hz, "off");
    g_c.shell_temp = 30;   /* 与 shell 侧 sd_shell_target 的缺省一致 */
    g_c.tick = 15;
    g_c.chg_unlock = 0;
    g_c.cool_unlock = 1;
    g_c.cells_mode = 0;
    g_c.ufcs_auto = 1;
    g_c.ufcs_mv = 4400;
    g_c.ufcs_t = 46;
    g_c.ovp_guard = 1;
    g_c.ovp_mv = 4575;
    g_c.boost = 1;
    g_c.boost_ma = 0;
    g_c.batt_stop = 40;    /* 真实电池到 40℃ 撤销伪装；0 关闭 */
    /* 默认事件级：0 只留 E，日志面板会空得没法排查 */
    g_c.log_level = 2;
}

int parse_i(const char *v, int def)
{
    if (!v || !*v) return def;
    if (!strcmp(v, "off")) return 0;
    char *e = NULL;
    long n = strtol(v, &e, 10);
    if (e == v) return def;
    return (int)n;
}

/* 只读 state.conf 里仍在用的键，删掉的键（wall/aggr/curr_max 等）出现也不认 */
void conf_load(void)
{
    /* 先回到默认值，再按文件覆盖：state.conf 被删掉（卸载/换包）时不能留着
     * 上一份配置，否则残留的守护会继续按旧值伪装。 */
    conf_defaults();
    FILE *f = fopen(g_state, "r");
    if (!f) return;
    char line[MAXLINE];
    while (fgets(line, sizeof line, f)) {
        char *p = line;
        while (*p == ' ' || *p == '\t') p++;
        if (*p == '#' || *p == '\n' || !*p) continue;
        char *eq = strchr(p, '=');
        if (!eq) continue;
        *eq = 0;
        char *k = p, *v = eq + 1;
        char *e = v + strlen(v);
        while (e > v && (e[-1] == '\n' || e[-1] == '\r' || e[-1] == ' ' || e[-1] == '\t')) *--e = 0;

        if (!strcmp(k, "temp_mode")) snprintf(g_c.temp_mode, sizeof g_c.temp_mode, "%s", v);
        else if (!strcmp(k, "shell_temp")) g_c.shell_temp = parse_i(v, 30);
        else if (!strcmp(k, "core_temp")) g_c.core_temp = parse_i(v, 0);
        else if (!strcmp(k, "noncore_temp")) g_c.noncore_temp = parse_i(v, 0);
        else if (!strcmp(k, "batt_spoof")) g_c.batt_spoof = parse_i(v, 0);
        else if (!strcmp(k, "batt_stop")) {
            int n = parse_i(v, 40);
            g_c.batt_stop = (n == 0 || (n >= 36 && n <= 50)) ? n : 40;
        }
        else if (!strcmp(k, "tick")) g_c.tick = parse_i(v, 15);
        else if (!strcmp(k, "chg_unlock")) g_c.chg_unlock = parse_i(v, 0);
        else if (!strcmp(k, "cool_unlock")) g_c.cool_unlock = parse_i(v, 1);
        else if (!strcmp(k, "overrides_off")) g_c.overrides_off = parse_i(v, 0);
        else if (!strcmp(k, "cells_mode")) g_c.cells_mode = parse_i(v, 0);
        else if (!strcmp(k, "ufcs_auto")) g_c.ufcs_auto = parse_i(v, 1);
        else if (!strcmp(k, "ufcs_mv")) g_c.ufcs_mv = parse_i(v, 4400);
        else if (!strcmp(k, "ufcs_t")) g_c.ufcs_t = parse_i(v, 46);
        else if (!strcmp(k, "ovp_guard")) g_c.ovp_guard = parse_i(v, 1);
        else if (!strcmp(k, "ovp_mv")) g_c.ovp_mv = parse_i(v, 4575);
        else if (!strcmp(k, "boost")) g_c.boost = parse_i(v, 1);
        else if (!strcmp(k, "boost_ma")) g_c.boost_ma = parse_i(v, 0);
        else if (!strcmp(k, "log_level")) g_c.log_level = parse_i(v, 2);
        else if (!strcmp(k, "hz")) snprintf(g_c.hz, sizeof g_c.hz, "%s", v);
        else if (!strcmp(k, "hz_hard")) g_c.hz_hard = parse_i(v, 0);
        else if (!strcmp(k, "hz_prev_mcfr")) snprintf(g_c.hz_prev_mcfr, sizeof g_c.hz_prev_mcfr, "%s", v);
    }
    fclose(f);

    /* 与 shell 版 _sd_clamp 的兜底值保持一致 */
    if (g_c.tick < 5 || g_c.tick > 300) g_c.tick = 15;
    if (g_c.shell_temp < 20 || g_c.shell_temp > 33) g_c.shell_temp = 30;
    if (g_c.log_level < 0 || g_c.log_level > 4) g_c.log_level = 2;
    if (g_c.temp_mode[0] == 0) snprintf(g_c.temp_mode, sizeof g_c.temp_mode, "off");
    if (g_c.ufcs_mv < 4000 || g_c.ufcs_mv > 4600) g_c.ufcs_mv = 4400;
    /* 0 = 不设温度墙；默认 46℃，36~100 才是熔断线；越界按默认处理 */
    if (g_c.ufcs_t != 0 && (g_c.ufcs_t < 36 || g_c.ufcs_t > 100)) g_c.ufcs_t = 46;
    /* dyn 是旧键值，等价 static */
    if (!strcmp(g_c.temp_mode, "dyn")) snprintf(g_c.temp_mode, sizeof g_c.temp_mode, "static");
}

/* 只改一行，其余保留。用于 batt_spoof 自行关闭等场景 */
int state_set(const char *k, const char *v)
{
    char tmp[340];
    struct stat sb;
    size_t cap = 8192;

    /* 按现有文件大小分配：以前固定 8KB，state.conf 超过就静默截断丢行。
     * 上限 256KB——再大说明文件已经坏了，读这么多也够把键找出来。 */
    if (stat(g_state, &sb) == 0 && sb.st_size > 0) cap = (size_t)sb.st_size + 4096;
    if (cap < 8192) cap = 8192;
    if (cap > 262144) cap = 262144;

    char *buf = malloc(cap), *out = malloc(cap);
    if (!buf || !out) { free(buf); free(out); return -1; }

    int fd = open(g_state, O_RDONLY | O_CLOEXEC);
    ssize_t r = 0;
    if (fd >= 0) {
        r = read(fd, buf, cap - 1);
        close(fd);
        if (r < 0) r = 0;
    }
    buf[r] = 0;

    size_t o = 0;
    int found = 0;
    char *p = buf;
    while (*p) {
        char *nl = strchr(p, '\n');
        size_t len = nl ? (size_t)(nl - p) + 1 : strlen(p);
        char tmpk[64];
        size_t kl = 0;
        while (kl < len && kl < sizeof tmpk - 1 && p[kl] != '=') kl++;
        memcpy(tmpk, p, kl);
        tmpk[kl] = 0;
        int w = (kl < len && !strcmp(tmpk, k));
        if (w) {
            o += snprintf(out + o, cap - o, "%s=%s\n", k, v);
            found = 1;
        } else if (o + len < cap) {
            memcpy(out + o, p, len);
            o += len;
        }
        if (!nl) break;
        p = nl + 1;
    }
    if (!found) o += snprintf(out + o, cap - o, "%s=%s\n", k, v);
    out[o] = 0;

    int rc = -1;
    snprintf(tmp, sizeof tmp, "%s.t.%d", g_state, (int)getpid());
    if (write_str(tmp, out) == 0 && rename(tmp, g_state) == 0) rc = 0;
    else unlink(tmp);
    free(buf); free(out);
    return rc;
}

