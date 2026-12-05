#include "qcmon.h"

/* ------------------------------------------------------------------ 基础 */

void on_term(int s) { (void)s; g_stop = 1; }
void on_usr1(int s) { (void)s; g_reload = 1; }

/* 清理/退出恢复会回写 module.prop 描述，先声明 */
void sync_desc(void);
void uf_release(const char *why);
int overrides_dir(char *out, size_t n);
void mount_watch(void);
/* 壳温写入带缓存，模式切换时要能重置 */
void shell_emul_reset(void);
/* cool_down 记日志要读电池电流与功率，定义在快照段 */
long chg_current(void);
int ps_num(const char *attr, long *out);
long uv_norm(long v);
int f_exists(const char *p);

/* 静态二进制没有 tzdata，localtime_r 会落 UTC，启动时拼一次 POSIX TZ 串 */
void tz_init(void)
{
    /* 优先用 service.sh 导出的 SD_TZ，popen 拿不到再问 date */
    const char *env = getenv("SD_TZ");
    char b[16] = {0};
    FILE *f = NULL;
    if (env && (env[0] == '+' || env[0] == '-')) {
        snprintf(b, sizeof b, "%s", env);
    } else {
        f = popen("/system/bin/date +%z 2>/dev/null", "r");
        if (!f) f = popen("date +%z 2>/dev/null", "r");
        if (!f) return;
        if (!fgets(b, sizeof b, f) || !(b[0] == '+' || b[0] == '-')) {
            pclose(f);
            return;
        }
    }
    if (isdigit((unsigned char)b[1]) && isdigit((unsigned char)b[2]) &&
        isdigit((unsigned char)b[3]) && isdigit((unsigned char)b[4])) {
        int hh = (b[1] - '0') * 10 + (b[2] - '0');
        int mm = (b[3] - '0') * 10 + (b[4] - '0');
        if (hh <= 14 && mm < 60) {
            char tz[32];
            /* POSIX 的符号与直觉相反：TZ="XXX-8" 表示 UTC+8 */
            snprintf(tz, sizeof tz, "XXX%c%d:%02d", b[0] == '-' ? '+' : '-', hh, mm);
            setenv("TZ", tz, 1);
            tzset();
        }
    }
    if (f) pclose(f);
}

void ts_str(char *out, size_t n)
{
    time_t t = time(NULL);
    struct tm tm;
    localtime_r(&t, &tm);
    strftime(out, n, "%m-%d %H:%M:%S", &tm);
}

/* 拼一个以 g_sys 为根的绝对路径 */
const char *rp(const char *rel, char *out, size_t n)
{
    snprintf(out, n, "%s%s", g_sys, rel);
    return out;
}

/* 读一行，去掉首尾空白与 CR。成功返回 0。 */
int read_line(const char *path, char *buf, size_t n)
{
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return -1;
    ssize_t r = read(fd, buf, n - 1);
    close(fd);
    if (r <= 0) return -1;
    buf[r] = 0;
    char *p = buf;
    while (*p == ' ' || *p == '\t') p++;
    char *e = p + strlen(p);
    while (e > p && (e[-1] == '\n' || e[-1] == '\r' || e[-1] == ' ' || e[-1] == '\t')) e--;
    *e = 0;
    if (p != buf) memmove(buf, p, strlen(p) + 1);
    return buf[0] ? 0 : -1;
}

int read_int(const char *path, int *out)
{
    char b[64];
    if (read_line(path, b, sizeof b) < 0) return -1;
    char *end = NULL;
    long v = strtol(b, &end, 10);
    if (end == b) return -1;
    *out = (int)v;
    return 0;
}

int write_str(const char *path, const char *s)
{
    int fd = open(path, O_WRONLY | O_CREAT | O_CLOEXEC | O_TRUNC, 0644);
    if (fd < 0) return -1;
    size_t len = strlen(s);
    ssize_t w = write(fd, s, len);
    close(fd);
    return (w == (ssize_t)len) ? 0 : -1;
}

void log_msg(const char *lvl, const char *tag, const char *fmt, ...)
{
    char t[32], msg[400], line[512];
    va_list ap;
    const char *l = "I";
    int need = 1;

    /* 与 shell 版一致：0 关（只留 E）/ 1 事件 / 2 现场 / 3 逐轮 / 4 调试。
     * 以前 I 级不看级别，log_level=0 也照样写，用户关了日志还在长。 */
    if (lvl && lvl[0] == 'W') { l = "W"; need = 1; }
    else if (lvl && lvl[0] == 'E') { l = "E"; need = 0; }
    else if (lvl && lvl[0] == 'D') { l = "D"; need = 3; }
    else { l = "I"; need = 1; }
    if (g_c.log_level < need) return;

    ts_str(t, sizeof t);
    va_start(ap, fmt);
    vsnprintf(msg, sizeof msg, fmt, ap);
    va_end(ap);
    snprintf(line, sizeof line, "%s %s [%s] %s\n", t, l, tag, msg);

    int fd = open(g_log, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644);
    if (fd < 0) return;
    if (write(fd, line, strlen(line)) < 0) { /* 日志写失败不影响守护 */ }
    close(fd);

    /* 与 shell 版一致：每 64 条看一次体积，超过 512KB 轮转一次 */
    g_log_rot++;
    if ((g_log_rot & 63) == 0) {
        struct stat st;
        if (stat(g_log, &st) == 0 && st.st_size > 524288) rename(g_log, g_log_old);
    }
}

void mkdir_p(const char *p)
{
    char tmp[300];
    snprintf(tmp, sizeof tmp, "%s", p);
    for (char *s = tmp + 1; *s; s++) {
        if (*s == '/') { *s = 0; mkdir(tmp, 0755); *s = '/'; }
    }
    mkdir(tmp, 0755);
}

int up_ticks(void)
{
    char p[MAXPATH], b[64];
    if (read_line(rp("/proc/uptime", p, sizeof p), b, sizeof b) < 0) return 0;
    return atoi(b);
}

/* ------------------------------------------------------------------ 描述同步 */

/* 元模块（NoMount / Magic Mount / Mountify / Hybrid Mount）激活时，
 * 配置文件的清单记在 nm.list 而不是 mounts.list，shell 版也是这么分的。
 * 目录名与 lib/qc.sh 里的 SD_MM_DIRS / sd_nm_active 保持一致。 */
const char *g_nm_dirs[] = { "/modules/meta-nomount", "/modules/nomount", NULL };

const char *g_mm_dirs[] = {
    "/modules/meta-hybrid_mount", "/modules/hybrid_mount",
    "/modules/meta-magic_mount", "/modules/meta-magic_mount-rs",
    "/modules/meta-mm", "/modules/magic_mount", "/modules/mountify",
    NULL
};

/* 目录存在、且没有 disable / remove 标记才算激活 */
int dir_active(const char *rel)
{
    char p[MAXPATH];
    struct stat st;

    snprintf(p, sizeof p, "%s%s", g_adb, rel);
    if (stat(p, &st) < 0 || !S_ISDIR(st.st_mode)) return 0;

    snprintf(p, sizeof p, "%s%s/disable", g_adb, rel);
    if (stat(p, &st) == 0) return 0;

    snprintf(p, sizeof p, "%s%s/remove", g_adb, rel);
    if (stat(p, &st) == 0) return 0;

    return 1;
}

int nm_or_mm_active(void)
{
    for (int i = 0; g_nm_dirs[i]; i++)
        if (dir_active(g_nm_dirs[i])) return 1;
    for (int i = 0; g_mm_dirs[i]; i++)
        if (dir_active(g_mm_dirs[i])) return 1;
    return 0;
}

/* 非空行计数（nm.list 用，shell 版是 wc -l，不去重） */
int count_lines(const char *path)
{
    char b[512];
    FILE *f = fopen(path, "r");
    if (!f) return 0;

    int n = 0;
    while (fgets(b, sizeof b, f)) {
        char *e = b;
        while (*e && *e != '\n' && *e != '\r') e++;
        *e = 0;
        if (*b) n++;
    }
    fclose(f);
    return n;
}

/* 与 shell 版的 sort -u | wc -l 对齐：同一路径重复挂载只算一项 */
int count_uniq(const char *path)
{
    char b[256];
    static char seen[64][MAXPATH];
    int n = 0, nseen = 0;

    FILE *f = fopen(path, "r");
    if (!f) return 0;
    while (fgets(b, sizeof b, f)) {
        char *e = b;
        while (*e && *e != '\n' && *e != '\r') e++;
        *e = 0;
        if (!b[0]) continue;

        int dup = 0;
        for (int i = 0; i < nseen; i++)
            if (!strcmp(seen[i], b)) { dup = 1; break; }
        if (dup) continue;

        if (nseen < 64) {
            snprintf(seen[nseen], MAXPATH, "%s", b);
            nseen++;
        }
        n++;
    }
    fclose(f);
    return n;
}

int mounts_count(void)
{
    char p[MAXPATH];

    /* 与 sd_desc_text 同一套分支：元模块激活且 nm.list 非空时用它 */
    if (nm_or_mm_active()) {
        snprintf(p, sizeof p, "%s/nm.list", g_data);
        int n = count_lines(p);
        if (n > 0) return n;
    }

    snprintf(p, sizeof p, "%s/mounts.list", g_data);
    return count_uniq(p);
}

void desc_build(char *out, size_t n)
{
    char gear[32], shape[96];
    int mode_static = !strcmp(g_c.temp_mode, "static");
    int mode_charge = !strcmp(g_c.temp_mode, "charge");

    if (mode_static || mode_charge) snprintf(gear, sizeof gear, "温度伪装 %d℃", g_c.shell_temp);
    else snprintf(gear, sizeof gear, "温度伪装关闭");

    int hv = hz_want();
    /* 没开高刷就什么都不写：描述是摘要，「高刷关闭」没有信息量 */
    if (!hv) shape[0] = 0;
    else if (g_c.hz_hard) snprintf(shape, sizeof shape, " · 高刷 %dHz 锁定", hv);
    else snprintf(shape, sizeof shape, " · 高刷 %dHz", hv);

    int mt = mounts_count();
    /* 状态段：这里只可能是「运行中」——描述是守护自己写的。刚装完/没跑起来
     * 那两种由 customize.sh 和 action.sh 走 shell 版 sd_desc_text 落下去。 */
    if (mt > 0) snprintf(out, n, "✅ 运行中 · %s%s · 配置 %d 项", gear, shape, mt);
    else snprintf(out, n, "✅ 运行中 · %s%s · 配置未挂载", gear, shape);
}

/* module.prop 里某个键的值。只在启动时读一次，目前用于通道闸。 */
int prop_key(const char *key, char *out, size_t n)
{
    if (!g_moddir[0]) return -1;
    char p[MAXPATH + 32];
    snprintf(p, sizeof p, "%s/module.prop", g_moddir);
    FILE *f = fopen(p, "r");
    if (!f) return -1;

    size_t kl = strlen(key);
    char line[MAXLINE];
    int rc = -1;
    while (fgets(line, sizeof line, f)) {
        if (strncmp(line, key, kl) || line[kl] != '=') continue;
        char *v = line + kl + 1;
        char *e = v + strlen(v);
        while (e > v && (e[-1] == '\n' || e[-1] == '\r' || e[-1] == ' ')) *--e = 0;
        snprintf(out, n, "%s", v);
        rc = 0;
        break;
    }
    fclose(f);
    return rc;
}

void sync_desc(void)
{
    if (!g_moddir[0]) return;
    char prop[MAXPATH + 32];
    snprintf(prop, sizeof prop, "%s/module.prop", g_moddir);
    if (access(prop, F_OK) != 0) return;

    char want[256], cur[256] = "";
    desc_build(want, sizeof want);

    FILE *f = fopen(prop, "r");
    if (!f) return;
    char line[MAXLINE], buf[8192];
    size_t o = 0;
    while (fgets(line, sizeof line, f)) {
        if (!strncmp(line, "description=", 12)) {
            char *e = line + strlen(line);
            while (e > line && (e[-1] == '\n' || e[-1] == '\r')) *--e = 0;
            snprintf(cur, sizeof cur, "%s", line + 12);
            o += snprintf(buf + o, sizeof buf - o, "description=%s\n", want);
        } else {
            o += snprintf(buf + o, sizeof buf - o, "%s", line);
        }
        if (o >= sizeof buf - MAXLINE) break;
    }
    fclose(f);
    if (!strcmp(cur, want)) return;

    char tmp[MAXPATH + 48];
    snprintf(tmp, sizeof tmp, "%s.t.%d", prop, (int)getpid());
    if (write_str(tmp, buf) < 0) return;
    if (rename(tmp, prop) < 0) unlink(tmp);
}

