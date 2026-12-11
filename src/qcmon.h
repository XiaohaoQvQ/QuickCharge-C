/* qcmon — Quick Charge 守护进程（C 版），与 lib/qc.sh 的 sd_daemon 一一对应 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
#include <fcntl.h>
#include <dirent.h>
#include <errno.h>
#include <signal.h>
#include <time.h>
#include <ctype.h>
#include <sys/stat.h>
#include <sys/mount.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <sys/xattr.h>

/* 版本号由 build-qcmon.sh 从 module.prop 注入，手改源码不会再和包版本脱节 */
#ifndef QC_VER
#define QC_VER "dev"
#endif
#define VER QC_VER

#define MAXZ 192
#define MAXLINE 512
#define MAXPATH 256
#define MAXCURR 24

/* 配置改写规则类型 */
enum { XF_NONE = 0, XF_HIGHTEMP, XF_CONTROL, XF_FPS, XF_LEGACY, XF_JSON, XF_QEGA, XF_CURVE };

typedef int (*walk_cb)(const char *path, void *ud);

/* 侵入作用域。shell 版没有单独的 shell 作用域：壳温走 emul_temp，不走 bind mount */
enum { SC_CORE = 1, SC_NONCORE, SC_BATT };

/* 温区分类，与 sd_zone_class 一一对应 */
enum { C_OTHER = 0, C_BATTERY, C_SHELL, C_CORE, C_BOARD };


typedef struct {
    char path[MAXPATH];
    char type[64];
    int cls;
} zone_t;


/* 电压红线阈值：单芯 mV */
#define OVP_WARN_DEF 4575
#define OVP_HARD     4610
#define OVP_RELEASE  4200

/* 配置，键名与 state.conf 相同 */
typedef struct {
    char temp_mode[16];
    int shell_temp;      /* 0=off */
    int core_temp;
    int noncore_temp;
    int batt_spoof;      /* 0=off */
    int batt_stop;       /* 真实电池到这条线撤销伪装；0=关闭 */
    int tick;
    int chg_unlock;       /* 1=压 0 解除 HAL 阶梯限流 */
    int cool_unlock;      /* 1=亮屏降流时写 cool_down=0（带复查） */
    int cells_mode;       /* 0=自动 1=单芯 2=双芯 */
    int ufcs_auto;        /* 1=识别到 UFCS/PPS 就接管票值 */
    int ufcs_mv;          /* 目标电池电压 mV */
    int ufcs_t;           /* 交还温度 ℃（超过就撤票） */
    int ovp_guard;        /* 1=电压红线开着：超阈值就撤票交还原厂 */
    int ovp_mv;           /* 软线阈值，单芯 mV */
    int boost;            /* 1=功率助推：在驱动给的 FCC 上逐档加 */
    int boost_ma;         /* >0 时固定压到这个值，0=自动爬坡 */
    int overrides_off;    /* 1=配置改写关闭，不挂覆盖层 */
    int log_level;
    char hz[8];          /* "off" 或数值 */
    int hz_hard;
    char hz_prev_mcfr[16];
} conf_t;




/* 运行时状态文件，命名与 shell 版一致 */
/* 配置覆盖层路径（对应 sd 版的 SD_OVERRIDES / SD_BACKUP / SD_MOUNTS / SD_BUILT / SD_NM_*） */




/* 遥测字段（对应 shell 的 _sd_last_cur 等） */

/* 上次成功应用的 core / noncore 目标，-1 表示未应用 */

/* 域不残留：上次伪装目标值，用来判断"这一轮要不要重做" */

/* 电池伪装 */

/* 亮屏快充 */

/* 高刷 */

/* 日志轮转计数 */

/* ---- 全局状态（定义散在各模块，这里只声明） ---- */
extern const char *CLS_NAME[];
extern zone_t g_z[MAXZ];
extern int g_zn;
extern int g_scanned;
extern int g_temp_fail;
extern conf_t g_c;
extern char g_data[MAXPATH];
extern char g_adb[128];
extern char g_state[300];
extern char g_log[320];
extern char g_log_old[320];
extern char g_run[300];
extern char g_moddir[MAXPATH];
extern char g_sys[128];
extern char g_ps[MAXPATH];
extern char g_therm[MAXPATH];
extern char g_zone_pref[64];
extern char g_bl[MAXPATH];
extern char g_fb[MAXPATH];
extern char g_oplus[MAXPATH];
extern char g_shellproc[MAXPATH];
extern char g_scr_orig[320], g_scr_way[320], g_scr_fail[320], g_fcc_norm[320];
extern char g_unlock_orig[320];
extern char g_ovp_hold[320];
extern char g_boost_tgt[320], g_boost_best[320], g_boost_pwr[320];
extern char g_boost_lock[320], g_boost_orig[320], g_boost_try[320];
extern long g_boost_at;
extern char g_spoof_flag[320];
extern char g_sensor[320];
extern char g_hb[320];
extern char g_votable[MAXPATH];
extern char g_mms[MAXPATH];
extern char g_oplus_usb[MAXPATH];
extern char g_uf_lease[MAXPATH + 32], g_uf_hold[MAXPATH + 32];
extern char g_uf_cool[MAXPATH + 32], g_uf_soft[MAXPATH + 32];
extern char g_uf_state_f[MAXPATH + 32];
extern char g_overrides[300], g_backup[300], g_mounts[320], g_built[300];
extern char g_nm_list[320], g_nm_root[300];
extern char g_cool_orig[320], g_cool_bad[320], g_cool_wait[320];
extern volatile sig_atomic_t g_stop;
extern volatile sig_atomic_t g_reload;
extern int g_screen_on;
extern int g_screen_n;
extern char g_bl_list[16][MAXPATH];
extern int g_bl_cnt;
extern int g_fb_blank;
extern char g_plat[8];
extern int g_tick_n;
extern char g_tl_real[24];
extern char g_tl_lim[16];
extern char g_tl_zone[64];
extern char g_tl_out[16];
extern int g_emul_ok;
extern int g_core_last, g_nc_last;
extern int g_spoof_val[5];
extern int g_spoof_ok[5];
extern int g_spoof_force;
extern int g_batt_sp_on;
extern int g_batt_sp_last;
extern int g_scr_on;
extern char g_scr_way_s[16];
extern int g_scr_cur;
extern char g_scr_node[64];
extern int g_hz_bad;
extern int g_log_rot;
extern const char *PS_NODES[];
extern int g_batt_ps;
extern char g_spoof_dir[MAXPATH];
extern int g_emul_last;
extern int g_shell_fmt;
extern char g_curr_nodes[MAXCURR][MAXPATH];
extern int g_curr_n;
extern int g_curr_ex;
extern char g_curr_plat[16];
extern long g_scr_fail_at;
extern char g_cool_path[MAXPATH];
extern int g_cool_none;
extern int g_cool_logged;
extern char g_chg_last[384];
extern char g_chg_key[384];
extern char g_chg_last_st[24];
extern long g_chg_at;
extern long g_chg_scan;
extern long g_pw_ring[5];
extern int g_pw_n;
extern int g_pw_st;
extern const char *g_nm_dirs[];
extern const char *g_mm_dirs[];
extern char g_lock[340];
extern char g_proto[16];
extern char g_proto_why[96];
extern char g_uf_dir[MAXPATH];
extern char g_uf_proto[8];
extern int g_uf_on, g_uf_ma, g_uf_val;
extern int g_uf_ua, g_uf_miss, g_uf_revive;
extern int g_uf_pmiss, g_uf_stmiss;
extern int g_uf_vusb_mv;
extern int g_pwr_prev, g_pwr_low, g_pwr_band, g_pwr_vprev;
extern int g_pwr_stmiss, g_pwr_drop_at, g_vdrop_at;
extern int g_ovp_n;
extern const char *CFG_DIRS[];
extern char g_nm_path[MAXPATH + 96];
extern int g_nm_ok, g_nm_bad;
extern char g_nm_why[192];
extern int g_tier_hit;

/* ---- 跨文件函数 ---- */
void on_term(int s);
void on_usr1(int s);
void sync_desc(void);
void uf_release(const char *why);
int overrides_dir(char *out, size_t n);
void mount_watch(void);
void shell_emul_reset(void);
long chg_current(void);
int ps_num(const char *attr, long *out);
long uv_norm(long v);
int f_exists(const char *p);
void tz_init(void);
void ts_str(char *out, size_t n);
const char *rp(const char *rel, char *out, size_t n);
int read_line(const char *path, char *buf, size_t n);
int read_int(const char *path, int *out);
int write_str(const char *path, const char *s);
void log_msg(const char *lvl, const char *tag, const char *fmt, ...);
void mkdir_p(const char *p);
int up_ticks(void);
void conf_defaults(void);
int parse_i(const char *v, int def);
void conf_load(void);
int state_set(const char *k, const char *v);
int is_not_temp(const char *t);
int is_hot_load(const char *t);
int cls_of(const char *t);
int in_scope(const char *t, int scope);
int fallback_ok(const char *t);
int temp_norm(const char *s);
int zone_temp(const zone_t *z);
int zone_unit(const char *zp);
void zones_scan(void);
int ps_attr(const char *attr, char *out, size_t n);
int batt_status(char *out, size_t n);
int batt_temp_ps(void);
int batt_rank(const char *t);
int pick_batt_zone(int *zi);
int batt_best(int zi, int *out);
int pick_sentinel(int *zi, int *cls_out);
int batt_spoof_on(void);
int sentinel_temp(int zi, int *out);
const char *spoof_dir(void);
int spoof_one(zone_t *z, int celsius);
int scope_fallback(int scope, int sent);
int spoof_satisfied(int scope, int celsius, int *total);
int spoof_apply(int scope, int celsius, int quiet);
void spoof_clear(void);
void spoof_clear_scope(int scope);
void shell_emul_reset(void);
void shell_fmt_detect(void);
void shell_emul(int celsius);
void plat_resolve(void);
void curr_prepare(void);
int curr_existing(void);
int scr_node(char *out, size_t n);
int scr_is_input(const char *p);
int scr_fcc_node(char *out, size_t n);
int scr_read_ma(const char *path, int *ma);
void scr_learn(void);
int scr_target(int *tgt);
void scr_release(void);
int scr_active(void);
void scr_save_orig(const char *path, const char *raw);
int scr_apply(void);
void scr_tick(void);
int cool_node(char *out, size_t n);
long cool_pwr_w(void);
void cool_restore(void);
void cool_tick(void);
void unlock_restore(void);
void unlock_note(const char *path, int cur);
void unlock_tick(void);
int path_num(const char *path, long *out);
int ps_num(const char *attr, long *out);
int oplus_num(const char *attr, long *out);
long uv_norm(long v);
void fmt_uv(long uv, int dec, char *out, size_t n);
long bcc_current(void);
long ua_norm(long v);
long chg_current(void);
long pw_median(long ma, int chg);
long chg_input(void);
void chg_line(char *out, size_t n, char *sig, size_t sn);
void chg_snapshot(int charging);
void screen_scan(void);
int screen_sample(void);
void screen_tick(void);
void batt_sp_off(void);
void batt_sp_guard(void);
void charge_batt_spoof(int shell_out);
void telemetry(void);
void hb_write(void);
int shell_target(void);
void charge_tick(void);
int cmd_capture(const char *cmd, char *out, size_t n);
int hz_want(void);
int hz_read_pair(int *peak, int *mn);
int hz_lowpower(void);
void hz_mcfr_on(void);
int hz_guard(void);
int dir_active(const char *rel);
int nm_or_mm_active(void);
int count_lines(const char *path);
int count_uniq(const char *path);
int mounts_count(void);
void desc_build(char *out, size_t n);
int prop_key(const char *key, char *out, size_t n);
void sync_desc(void);
void spoof_pending(void);
void lock_acquire(void);
void lock_release(void);
void restore_all(void);
void paths_init(void);
void apply_core_nc(int force);
int next_tick(void);
int loop_once(int *mode_changed);
void getprop_v(const char *k, char *out, size_t n);
int count_tree(const char *dir);
int count_mounts_under(const char *prefix);
void log_env(void);
int path_str(const char *p, char *out, size_t n);
int usb_present(void);
int mms_bit(const char *name);
int proto_votable(void);
void proto_forget(void);
void proto_resolve(void);
int cells_count(void);
int uf_auto_on(void);
int uf_tmax(void);
int uf_locate(const char *p);
int uf_read(void);
int uf_put(int ma);
int uf_active(void);
int uf_vusb(void);
int uf_batt_mv(int *out);
int uf_next(int ma, int mv, int *out);
void uf_mark(const char *path, int win);
int uf_window_ok(const char *path, int def);
void uf_release(const char *why);
void uf_note_soft(const char *msg);
int uf_charging(void);
int uf_engage(const char *p);
void pwr_detail(char *out, size_t n);
void uf_tick(void);
void uf_recover(void);
int vband(long v);
void vtxt(long v, char *out, size_t n);
void pwr_drop_watch(void);
int ovp_mv(void);
int boost_on(void);
void daemon_detach_env(void);
void boost_reset(void);
void boost_tick(void);
void boost_hold(void);
int app_boost(int argc, char **argv);
void ovp_fire(int mv, int hard);
void ovp_tick(void);
void uf_state_write_line(char *out, size_t n);
int app_ufcs(int argc, char **argv);
int count_files(const char *dir);
const char *proto_text(void);
void app_check(void);
int f_exists(const char *p);
long f_size(const char *p);
long f_num(const char *p, long def);
int pid_alive(long pid);
int mod_present(void);
long daemon_pid(void);
long hb_age(void);
int module_dir_ok(const char *d);
int nm_active(void);
const char *mm_dir(void);
const char *mm_name(void);
int overrides_dir(char *out, size_t n);
int mounts_alive(void);
const char *mount_mode(char *nm_list, size_t n);
const char *scr_state(void);
void real_temp(int *real, char *zone, size_t zn, const char **src);
void app_help(void);
void app_status(void);
int conf_key(const char *k, char *out, size_t n);
void daemon_kick(void);
int app_get(int argc, char **argv);
int app_set(int argc, char **argv);
int log_line_match(const char *l, int mode);
int app_log(int argc, char **argv);
int state_int(const char *k, int def, int lo, int hi);
void dir_of(const char *path, char *out, size_t n);
void mkdir_for(const char *path);
int copy_file(const char *src, const char *dst);
int same_file(const char *a, const char *b);
void rm_rf(const char *p);
void walk_dir(const char *dir, int depth, int maxdepth, walk_cb cb, void *ud);
char *str_repl(const char *s, const char *pat, const char *rep, int word_before);
char *str_repl_g(char *s, const char *pat, const char *rep, int word_before);
char *xf_line(char *l, int kind, const char *sn, double fps_tgt);
int xf_kind(const char *name);
int xml_balanced(const char *path);
int xml_lead_ok(const char *path);
long count_tags(const char *path);
long count_braces(const char *path);
int verify_xml(const char *src, const char *dst);
int verify_json(const char *src, const char *dst);
int xf_curve(const char *src, const char *dst, int off);
int transform_one(const char *src, const char *dst);
int state_int(const char *k, int def, int lo, int hi);
long ovr_count(void);
void cfg_fingerprint(char *out, size_t n);
int ovr_rebuild_guard(void);
int selft_hit(const char *path, void *ud);
int build_hit(const char *path, void *ud);
int build_overrides(void);
int run_cmd(char *const av[], int secs, char *out, size_t outn);
int nm_bin(void);
int nm_health(void);
int nm_reload(void);
int ctx_copy(const char *ref, const char *dst);
int perm_copy(const char *ref, const char *dst);
int nm_mirror(void);
int nm_needs_inject(void);
void nm_purge(void);
int nm_adopt(void);
int mounts_root_ok(void);
int mounted_mp(const char *mp);
int overrides_state(const char **why, int *hit, int *all);
void umount_module_mounts(void);
void umount_overrides(int purge);
int mount_overrides(void);
void mount_watch(void);
int app_cfg(void);
int app_mount_cmd(void);
int app_umount_cmd(void);
int app_rebuild_cmd(void);
int app_ovr(int argc, char **argv);
int ovp_warn_mv(void);
int app_ovp(int argc, char **argv);
void ensure_daemon(void);
void daemon_stop(void);
int set_temp(const char *mode, const char *ts);
int set_scope(int scope, const char *v);
void rebuild_after_batt(void);
int set_batt(const char *v);
int set_pscale(const char *v);
int set_base(const char *v);
int set_unlock(const char *v);
int set_cool(const char *v);
int set_cells(const char *v);
int set_level(const char *v);
void hz_apply_settings(int v);
void hz_boot(void);
void hz_clear_settings(void);
int set_hz(const char *v, const char *mode);
int set_hzguard(const char *v);
int app_restart(void);
int app_reboot_safe(void);
int app_reset(void);
int app_snap(void);
const char *module_state(const char **why);
long sensor_age(void);
void json_str(const char *s);
int app_json(void);
int app_power(void);
int app_env(void);
int app_probe(void);
int app_diag(int argc, char **argv);
int app_menu(void);
void tier_pair(const char *attr, const char *desc);
int app_tiers(void);
void raw_log(const char *s);
void log_section(const char *tag, const char *extra);
void boot_id(char *out, size_t n);
void pfs_path(char *out, size_t n);
void phase_write(const char *step);
int phase_step(char *out, size_t n);
int phase_fresh(void);
void log_up_path(char *out, size_t n);
void log_reset_all(void);
int log_is_current(void);
void stale_clean(void);
void conf_del_key(const char *k);
int daemon_launch(void);
int boot_completed(void);
int app_pfs(void);
int app_service(void);
void desc_set(const char *want);
int app_install(void);
int app_uninstall(void);

/* 扫描时漏掉的两处（定义在 cfg/probe 段） */
extern const char *CFG_DIRS[];
extern char g_proto[16];
extern char g_proto_why[96];
