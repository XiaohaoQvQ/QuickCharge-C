#include "qcmon.h"

/* 全局状态定义：原单文件头部的那一批，拆分后集中在这里 */
const char *CLS_NAME[] = { "other", "battery", "shell", "core", "board" };
zone_t g_z[MAXZ];
int g_zn = 0;
int g_scanned = 0;
int g_temp_fail = 0;
conf_t g_c;
char g_data[MAXPATH] = "/data/adb/quickcharge";
char g_adb[128] = "/data/adb";   /* 元模块目录的父路径，测试可用 SD_ADB 覆盖 */
char g_state[300];
char g_log[320];
char g_log_old[320];
char g_run[300];
char g_moddir[MAXPATH] = "";
char g_sys[128] = "";       /* 测试用：把 / 换成别的根，真机留空 */
char g_ps[MAXPATH];
char g_therm[MAXPATH];
char g_zone_pref[64] = "thermal_zone";
char g_bl[MAXPATH];
char g_fb[MAXPATH];
char g_oplus[MAXPATH];
char g_shellproc[MAXPATH];
char g_scr_orig[320], g_scr_way[320], g_scr_fail[320], g_fcc_norm[320];
char g_unlock_orig[320];
char g_ovp_hold[320];
char g_boost_tgt[320], g_boost_best[320], g_boost_pwr[320];
char g_boost_lock[320], g_boost_orig[320], g_boost_try[320];
long g_boost_at = 0;
char g_spoof_flag[320];
char g_sensor[320];
char g_hb[320];
char g_votable[MAXPATH];
char g_mms[MAXPATH];
char g_oplus_usb[MAXPATH];
char g_uf_lease[MAXPATH + 32], g_uf_hold[MAXPATH + 32];
char g_uf_cool[MAXPATH + 32], g_uf_soft[MAXPATH + 32];
char g_uf_state_f[MAXPATH + 32];
char g_overrides[300], g_backup[300], g_mounts[320], g_built[300];
char g_nm_list[320], g_nm_root[300];
char g_cool_orig[320], g_cool_bad[320], g_cool_wait[320];
volatile sig_atomic_t g_stop = 0;
volatile sig_atomic_t g_reload = 0;
int g_screen_on = 1;
int g_screen_n = 0;
char g_bl_list[16][MAXPATH];
int g_bl_cnt = -1;
int g_fb_blank = -1;
char g_plat[8] = "";
int g_tick_n = 0;
char g_tl_real[24] = "";
char g_tl_lim[16] = "";
char g_tl_zone[64] = "";
char g_tl_out[16] = "";
int g_emul_ok = -1;
int g_core_last = -1, g_nc_last = -1;
int g_spoof_val[5] = { 0, 0, 0, 0, 0 };
int g_spoof_ok[5] = { 0, 0, 0, 0, 0 };
int g_spoof_force = 0;
int g_batt_sp_on = 0;
int g_batt_sp_last = 0;
int g_scr_on = 0;
char g_scr_way_s[16] = "";
int g_scr_cur = 0;          /* 接管时 FCC 节点实读值，只用于日志 */
char g_scr_node[64] = "";
int g_hz_bad = 0;
int g_log_rot = 0;
