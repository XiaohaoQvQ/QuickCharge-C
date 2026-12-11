#include "qcmon.h"

/* ------------------------------------------------------------------ 电芯数 */

int cells_count(void)
{
    if (g_c.cells_mode == 1 || g_c.cells_mode == 2) return g_c.cells_mode;

    char p[MAXPATH + 64], raw[96];
    snprintf(p, sizeof p, "%s/aging_ffc_data", g_oplus);
    if (path_str(p, raw, sizeof raw) == 0) {
        char *c1 = strchr(raw, ',');
        if (c1) {
            char *c2 = strchr(c1 + 1, ',');
            if (c2) *c2 = 0;
            if (!strcmp(c1 + 1, "2")) return 2;
            if (!strcmp(c1 + 1, "1")) return 1;
        }
    }
    long v = -1;
    snprintf(p, sizeof p, "%s/battery/voltage_now", g_ps);
    if (path_num(p, &v) < 0) {
        snprintf(p, sizeof p, "%s/voltage_now", g_ps);
        path_num(p, &v);
    }
    v = uv_norm(v);
    if (v >= 6000000 && v <= 9600000) return 2;
    return 1;
}

/* ------------------------------------------------------------------ 电池 */

const char *PS_NODES[] = { "battery", "mtk-battery", "mtk-gauge", "bms", NULL };

int ps_attr(const char *attr, char *out, size_t n)
{
    for (int i = 0; PS_NODES[i]; i++) {
        char p[MAXPATH + 96];
        snprintf(p, sizeof p, "%s/%s/%s", g_ps, PS_NODES[i], attr);
        if (read_line(p, out, n) == 0) return 0;
    }
    return -1;
}

int batt_status(char *out, size_t n)
{
    if (ps_attr("status", out, n) == 0) return 0;
    snprintf(out, n, "Unknown");
    return -1;
}

/* 与 sd_batt_temp_v 一致：四个 temp 节点，再退到 uevent 的 TEMP= */
int batt_temp_ps(void)
{
    char b[128], p[MAXPATH + 96];
    for (int i = 0; PS_NODES[i]; i++) {
        snprintf(p, sizeof p, "%s/%s/temp", g_ps, PS_NODES[i]);
        if (read_line(p, b, sizeof b) < 0) continue;
        int v = temp_norm(b);
        if (v >= 10 && v <= 120) return v;
    }
    for (int i = 0; PS_NODES[i]; i++) {
        snprintf(p, sizeof p, "%s/%s/uevent", g_ps, PS_NODES[i]);
        FILE *f = fopen(p, "r");
        if (!f) continue;
        while (fgets(b, sizeof b, f)) {
            if (!strncmp(b, "TEMP=", 5)) {
                int v = temp_norm(b + 5);
                if (v >= 10 && v <= 120) { fclose(f); return v; }
            }
        }
        fclose(f);
    }
    /* MTK 机型（mt6991 的 PKB110）power_supply 下没有温度节点，只有热区里有。
     * 退到电池类温区，否则电池温区伪装整个失效：读不到温度就不知道该不该压、
     * 压到多少，系统继续按真实温度设 cool_down，功率一路被压。 */
    {
        int zi = -1;
        if (pick_batt_zone(&zi) == 0) {
            int v = zone_temp(&g_z[zi]);
            if (v >= 10 && v <= 120) return v;
        }
    }
    return -1000;
}/* ------------------------------------------------------------------ 哨兵 */

/* 电池类温区分三档：0 = 电芯本体，1 = 其它 batt*，2 = 连接器/充电侧。
 * 一加/OPPO 上 batt-therm 挂在电池连接器旁，比电芯 NTC 高 8~12℃，
 * 直接当电池用会让 real 虚高、壳温目标算高，还容易顶到系统温度墙。 */
int batt_rank(const char *t)
{
    if (!t || !*t) return 9;
    if (strstr(t, "therm") || strstr(t, "conn") || strstr(t, "chg")) return 2;
    if (!strcasecmp(t, "battery") || !strcasecmp(t, "batt")) return 0;
    return 1;
}

int pick_batt_zone(int *zi)
{
    int best = -1, bestr = 9;
    for (int i = 0; i < g_zn; i++) {
        if (g_z[i].cls != C_BATTERY) continue;
        if (is_hot_load(g_z[i].type)) continue;
        if (zone_temp(&g_z[i]) < -100) continue;
        int r = batt_rank(g_z[i].type);
        if (r < bestr) { bestr = r; best = i; if (r == 0) break; }
    }
    if (best < 0) return -1;
    *zi = best;
    return 0;
}

/* 1 = 本次 real 取自电量计（温区判为连接器侧或温区不可用），遥测里的 zone 要跟着改 */
int g_batt_ps;

/* 与 sd_batt_best_v 一致：温区值与电量计值都在合理区间时优先温区，
 * 但温区明显高于电量计（连接器侧）时改用电量计。 */
int batt_best(int zi, int *out)
{
    int zv = -1000, pv = -1000;
    g_batt_ps = 0;
    if (zi >= 0) {
        zv = zone_temp(&g_z[zi]);
        if (zv < 8 || zv > 90) zv = -1000;
    }
    pv = batt_temp_ps();
    if (pv >= 5 && pv <= 80) { /* keep */ } else pv = -1000;

    if (zv > -100 && pv > -100) {
        if (batt_rank(g_z[zi].type) > 0 && zv - pv > 8) { g_batt_ps = 1; *out = pv; return 0; }
        *out = zv;
        return 0;
    }
    if (zv > -100) { *out = zv; return 0; }
    if (pv > -100) { g_batt_ps = 1; *out = pv; return 0; }
    return -1;
}

int pick_sentinel(int *zi, int *cls_out)
{
    static const int PASSES[] = { C_BATTERY, C_BOARD, C_OTHER, -1 };
    for (int p = 0; PASSES[p] >= 0; p++) {
        for (int i = 0; i < g_zn; i++) {
            if (g_z[i].cls != PASSES[p]) continue;
            if (is_hot_load(g_z[i].type)) continue;
            if (zone_temp(&g_z[i]) < -100) continue;
            *zi = i;
            if (cls_out) *cls_out = g_z[i].cls;
            return 0;
        }
    }
    /* 最后一轮：热点也认，总比没有哨兵强 */
    for (int i = 0; i < g_zn; i++) {
        if (!is_hot_load(g_z[i].type)) continue;
        if (g_z[i].cls == C_CORE || g_z[i].cls == C_SHELL) continue;
        if (zone_temp(&g_z[i]) < -100) continue;
        *zi = i;
        if (cls_out) *cls_out = g_z[i].cls;
        return 0;
    }
    return -1;
}

int batt_spoof_on(void)
{
    return g_c.batt_spoof >= 20 && g_c.batt_spoof <= 45;
}

/* 哨兵温度：电池伪装开着时必须读电量计，否则读到的就是自己写进去的假值 */
int sentinel_temp(int zi, int *out)
{
    if (zi < 0) return -1;
    if (g_z[zi].cls == C_BATTERY) {
        if (batt_spoof_on()) {
            int v = batt_temp_ps();
            if (v > -100) { *out = v; return 0; }
        }
        return batt_best(zi, out);
    }
    int v = zone_temp(&g_z[zi]);
    if (v < -100) return -1;
    *out = v;
    return 0;
}

