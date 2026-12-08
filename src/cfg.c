#include "qcmon.h"

/* ---------------------------------------------------------- 配置运行时辅助 */

/* sd_state_int：读 state.conf 的整数键，缺省/非法用 def，再夹到 [lo,hi] */
int state_int(const char *k, int def, int lo, int hi)
{
    int v = def;
    FILE *f = fopen(g_state, "r");
    if (f) {
        char b[512];
        size_t kl = strlen(k);
        while (fgets(b, sizeof b, f)) {
            if (!strncmp(b, k, kl) && b[kl] == '=') {
                char *e = NULL;
                long x = strtol(b + kl + 1, &e, 10);
                if (e != b + kl + 1) v = (int)x;
                break;
            }
        }
        fclose(f);
    }
    if (v < lo) v = lo;
    if (v > hi) v = hi;
    return v;
}

long ovr_count(void)
{
    int n = count_tree(g_overrides);
    return n > 0 ? n : 0;
}

/* 与 sd_fingerprint 同构成：系统版本 + 版本号 + 曲线偏移 + 电池伪装 */
void cfg_fingerprint(char *out, size_t n)
{
    char id[96] = "", sp[32] = "", vc[16] = "", bs[16] = "off";
    getprop_v("ro.build.display.id", id, sizeof id);
    getprop_v("ro.build.version.security_patch", sp, sizeof sp);
    if (prop_key("versionCode", vc, sizeof vc) != 0 && !vc[0])
        prop_key("versioncode", vc, sizeof vc);
    if (!vc[0]) snprintf(vc, sizeof vc, "0");
    if (g_c.batt_spoof > 0) snprintf(bs, sizeof bs, "%d", g_c.batt_spoof);
    snprintf(out, n, "%s-%s-%s-%d-%s", id, sp, vc,
             state_int("curve_offset", 120, 0, 300), bs);
}

int ovr_rebuild_guard(void)
{
    char p[MAXPATH + 32];
    snprintf(p, sizeof p, "%s/ovr.try", g_run);
    long last = f_num(p, 0);
    long now = up_ticks();
    /* now < last 说明是上一次开机记的（uptime 归零），作废重来 */
    if (now < last) last = 0;
    if (now - last < 20) return 0;
    char b[32];
    snprintf(b, sizeof b, "%ld\n", now);
    write_str(p, b);
    return 1;
}

/* 产物自检：改写只是文本替换，语义可能被改坏 */
struct selft_ud { int bad_true, bad_lines; };

int selft_hit(const char *path, void *ud)
{
    struct selft_ud *u = ud;
    const char *name = strrchr(path, '/');
    name = name ? name + 1 : path;

    if (!strncmp(name, "sys_high_temp_protect_", 22)) {
        FILE *f = fopen(path, "r");
        if (!f) return 0;
        char b[1024];
        int n = 0;
        while (fgets(b, sizeof b, f)) {
            const char *p = b;
            while ((p = strstr(p, "=\"true\""))) { n++; p += 7; }
        }
        fclose(f);
        if (n) {
            const char *rel = path + strlen(g_overrides);
            log_msg("W", "override", "自检: %s 仍有 %d 处 true", rel, n);
            u->bad_true += n;
        }
    } else if (!strncmp(name, "charging_", 9)) {
        const char *rel = path + strlen(g_overrides);
        char src[MAXPATH + 96];
        snprintf(src, sizeof src, "%s%s", g_backup, rel);
        if (!f_exists(src)) return 0;
        int a = count_lines(src), b = count_lines(path);
        if (a != b) {
            log_msg("W", "override", "自检: %s 行数 %d → %d", rel, a, b);
            u->bad_lines++;
        }
    }
    return 0;
}

struct build_ud {
    const char *base;
    int ok, skip, same, fail;
};

int build_hit(const char *path, void *ud)
{
    struct build_ud *u = ud;
    const char *name = strrchr(path, '/');
    name = name ? name + 1 : path;
    if (xf_kind(name) == XF_NONE) return 0;

    const char *rel = path;
    size_t sl = strlen(g_sys);
    if (sl && !strncmp(rel, g_sys, sl)) rel += sl;
    if (*rel != '/') return 0;

    /* 备份是给用户手取的存档，模块不自动回滚 */
    char bk[MAXPATH + 96];
    snprintf(bk, sizeof bk, "%s%s", g_backup, rel);
    if (!f_exists(bk)) {
        mkdir_for(bk);
        if (copy_file(path, bk) != 0)
            log_msg("W", "override", "备份失败: %s", path);
    }

    char dst[MAXPATH + 96];
    snprintf(dst, sizeof dst, "%s%s", g_overrides, rel);
    switch (transform_one(path, dst)) {
    case 0:  u->ok++;   break;
    case 2:  u->skip++; break;
    case 3:  u->same++; break;
    default: u->fail++; break;
    }
    return 0;
}

int build_overrides(void)
{
    char fp[256];

    if (g_c.overrides_off) {
        log_msg("I", "override", "配置改写已关闭(overrides off)，跳过生成");
        return 0;
    }
    if (!g_overrides[0] || !strcmp(g_overrides, "/") || !strcmp(g_overrides, "/files")) {
        log_msg("E", "override", "覆盖层路径异常(%s)，中止", g_overrides);
        return 1;
    }

    cfg_fingerprint(fp, sizeof fp);
    long fc = ovr_count();

    /* 指纹相同只是「同一份系统配置」，不代表覆盖层还在：模块更新会把 files 整个换掉 */
    if (f_exists(g_built)) {
        char old[256] = "";
        read_line(g_built, old, sizeof old);
        if (!strcmp(old, fp)) {
            if (fc > 0) {
                log_msg("I", "override", "配置已是最新(%s)，沿用 %ld 个文件", fp, fc);
                return 0;
            }
            log_msg("W", "override", "指纹一致但覆盖层是空的（只有目录残骸），重建");
        }
    }

    log_msg("I", "override", "开始生成，指纹=%s", fp);
    rm_rf(g_overrides);
    mkdir_p(g_overrides);
    mkdir_p(g_run);

    for (int i = 0; CFG_DIRS[i]; i++) {
        char base[MAXPATH + 64];
        snprintf(base, sizeof base, "%s%s", g_sys, CFG_DIRS[i]);
        if (!f_exists(base)) continue;

        struct build_ud u;
        memset(&u, 0, sizeof u);
        u.base = CFG_DIRS[i];
        walk_dir(base, 0, 2, build_hit, &u);
        if (u.ok + u.skip + u.same + u.fail > 0)
            log_msg("I", "override", "%s: 改写 %d · 无差异 %d · 跳过 %d · 失败 %d",
                    CFG_DIRS[i], u.ok, u.same, u.skip, u.fail);
    }

    struct selft_ud su;
    memset(&su, 0, sizeof su);
    walk_dir(g_overrides, 0, 32, selft_hit, &su);

    write_str(g_built, fp);

    /* 扫描清单：日志里列出来，才知道这一轮到底看了哪些目录 */
    {
        char list[512] = "";
        for (int i = 0; CFG_DIRS[i]; i++) {
            char base[MAXPATH + 64];
            snprintf(base, sizeof base, "%s%s", g_sys, CFG_DIRS[i]);
            if (!f_exists(base)) continue;
            size_t l = strlen(list);
            snprintf(list + l, sizeof list - l, "%s ", CFG_DIRS[i] + 1);
        }
        log_msg("I", "override", "扫描: %s", list);
    }

    fc = ovr_count();
    if (fc == 0)
        log_msg("W", "override", "生成结果为空：本机没有可改写的配置，或本轮源文件不可读");
    else
        log_msg("I", "override", "生成完成，文件数=%ld", fc);
    return 0;
}

/* ------------------------------------------------------------ 外部命令调用 */

/* fork+exec，超时硬杀；out 非空时收 stdout（最多 outn-1 字节，其余丢弃但不阻塞） */
int run_cmd(char *const av[], int secs, char *out, size_t outn)
{
    int pfd[2] = { -1, -1 };
    if (out && outn) {
        if (pipe(pfd) != 0) return -1;
    }
    pid_t pid = fork();
    if (pid < 0) {
        if (pfd[0] >= 0) { close(pfd[0]); close(pfd[1]); }
        return -1;
    }
    if (pid == 0) {
        if (pfd[0] >= 0) {
            dup2(pfd[1], 1);
            close(pfd[0]);
            close(pfd[1]);
        } else {
            int fd = open("/dev/null", O_WRONLY);
            if (fd >= 0) { dup2(fd, 1); dup2(fd, 2); close(fd); }
        }
        execv(av[0], av);
        _exit(127);
    }

    if (pfd[0] >= 0) {
        close(pfd[1]);
        size_t o = 0;
        char b[256];
        ssize_t r;
        while ((r = read(pfd[0], b, sizeof b)) > 0) {
            for (ssize_t i = 0; i < r; i++)
                if (o < outn - 1) out[o++] = b[i];
        }
        out[o] = 0;
        close(pfd[0]);
    }

    int st = 0;
    for (int i = 0; i < secs * 20; i++) {
        pid_t w = waitpid(pid, &st, WNOHANG);
        if (w == pid) return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
        if (w < 0) return -1;
        struct timespec ts = { 0, 50 * 1000 * 1000 };
        nanosleep(&ts, NULL);
    }
    kill(pid, SIGKILL);
    waitpid(pid, &st, 0);
    return -2;
}

/* ------------------------------------------------------------- NoMount 通道 */

char g_nm_path[MAXPATH + 96];
int g_nm_ok = 0, g_nm_bad = 0;
char g_nm_why[192];

int nm_bin(void)
{
    static const char *SUB[] = {
        "/modules/meta-nomount/bin/arm64-v8a/nm",
        "/modules/meta-nomount/bin/arm64/nm",
        "/modules/meta-nomount/bin/nm",
        "/modules/meta-nomount/bin/arm64-v8a/nomount",
        "/modules/meta-nomount/bin/arm64/nomount",
        "/modules/meta-nomount/bin/nomount",
        "/modules/nomount/bin/arm64-v8a/nm",
        "/modules/nomount/bin/arm64/nm",
        "/modules/nomount/bin/nm",
        "/modules/nomount/bin/arm64-v8a/nomount",
        "/modules/nomount/bin/arm64/nomount",
        "/modules/nomount/bin/nomount",
        "/nomount/bin/nm",
        "/nomount/bin/nomount",
        "/ksu/bin/nm",
        "/ap/bin/nm",
        NULL
    };
    char p[MAXPATH + 96];
    for (int i = 0; SUB[i]; i++) {
        snprintf(p, sizeof p, "%s%s", g_adb, SUB[i]);
        if (access(p, X_OK) == 0) {
            snprintf(g_nm_path, sizeof g_nm_path, "%s", p);
            return 0;
        }
    }
    /* PATH 里的同名命令要认一下：`nm` 很可能是 binutils（部分 ROM 自带）。
     * NoMount 的 `nm ver` 打印驱动协议版本并以 0 退出，用它区分。 */
    static const char *CN[] = { "nm", "nomount", NULL };
    for (int i = 0; CN[i]; i++) {
        char cmd[64], got[MAXPATH + 96] = "";
        snprintf(cmd, sizeof cmd, "command -v %s 2>/dev/null", CN[i]);
        if (cmd_capture(cmd, got, sizeof got) != 0) continue;
        got[strcspn(got, "\r\n")] = 0;
        if (!got[0] || access(got, X_OK) != 0) continue;
        char *av[] = { got, "ver", NULL };
        if (run_cmd(av, 5, NULL, 0) == 0) {
            snprintf(g_nm_path, sizeof g_nm_path, "%s", got);
            return 0;
        }
    }
    return -1;
}

int nm_health(void)
{
    if (nm_bin() != 0) {
        snprintf(g_nm_why, sizeof g_nm_why, "找不到 nm 命令（NoMount 未安装或路径不同）");
        return 0;
    }
    char *av[] = { g_nm_path, "ver", NULL };
    if (run_cmd(av, 5, NULL, 0) != 0) {
        snprintf(g_nm_why, sizeof g_nm_why, "NoMount 无响应（nm ver 超时）");
        return 0;
    }
    return 1;
}

/* sd_nm_reload 的锁：同一时刻只允许一处注入 */
int nm_reload(void)
{
    char lock[MAXPATH + 32], at[MAXPATH + 40];
    g_nm_ok = 0;
    g_nm_bad = 0;
    g_nm_why[0] = 0;

    if (!nm_health()) return 1;
    if (f_size(g_nm_list) <= 0) {
        snprintf(g_nm_why, sizeof g_nm_why, "nm.list 为空");
        return 1;
    }

    snprintf(lock, sizeof lock, "%s/nm.lock", g_run);
    snprintf(at, sizeof at, "%s/at", lock);
    mkdir_p(g_run);
    if (mkdir(lock, 0755) != 0) {
        long lt = f_num(at, 0);
        long now = up_ticks();
        /* 上一次开机留下的锁（uptime 归零）：直接作废，别当成「正在注入」 */
        if (now < lt) lt = 0;
        if (now - lt < 60) {
            snprintf(g_nm_why, sizeof g_nm_why, "另一处正在注入，本轮跳过");
            return 1;
        }
        rm_rf(lock);
        if (mkdir(lock, 0755) != 0) {
            snprintf(g_nm_why, sizeof g_nm_why, "另一处正在注入，本轮跳过");
            return 1;
        }
    }
    {
        char b[32];
        snprintf(b, sizeof b, "%d\n", up_ticks());
        write_str(at, b);
    }

    int ok = 0, bad = 0;
    char firstbad[300] = "";
    FILE *f = fopen(g_nm_list, "r");
    if (f) {
        char rel[MAXPATH + 64];
        while (fgets(rel, sizeof rel, f)) {
            rel[strcspn(rel, "\r\n")] = 0;
            if (!rel[0] || strstr(rel, "..")) continue;
            char dst[MAXPATH + 96];
            snprintf(dst, sizeof dst, "%s/%s", g_nm_root, rel);
            if (!f_exists(dst)) {
                bad++;
                if (!firstbad[0]) snprintf(firstbad, sizeof firstbad, "/%s", rel);
                continue;
            }
            char mrel[MAXPATH + 64], *adv[] = { g_nm_path, "del", mrel, NULL };
            snprintf(mrel, sizeof mrel, "/%s", rel);
            run_cmd(adv, 10, NULL, 0);
            char *aav[] = { g_nm_path, "add", mrel, dst, NULL };
            if (run_cmd(aav, 10, NULL, 0) == 0) {
                ok++;
            } else {
                bad++;
                if (!firstbad[0]) snprintf(firstbad, sizeof firstbad, "/%s", rel);
            }
        }
        fclose(f);
    }
    rm_rf(lock);

    g_nm_ok = ok;
    g_nm_bad = bad;
    if (ok > 0 && bad == 0) return 0;
    if (bad > 0)
        snprintf(g_nm_why, sizeof g_nm_why, "nm add 成功 %d 失败 %d（首个失败 %s）",
                 ok, bad, firstbad[0] ? firstbad : "?");
    else
        snprintf(g_nm_why, sizeof g_nm_why, "nm.list 里没有可注入的文件");
    return 1;
}

/* 把参考文件的 SELinux 上下文贴到 dst 上（ls -Z 那一套换成 getxattr/setxattr） */
int ctx_copy(const char *ref, const char *dst)
{
    char ctx[256];
    ssize_t n = getxattr(ref, "security.selinux", ctx, sizeof ctx - 1);
    if (n <= 0) return -1;
    ctx[n] = 0;
    return setxattr(dst, "security.selinux", ctx, (size_t)n + 1, 0);
}

int perm_copy(const char *ref, const char *dst)
{
    struct stat st;
    if (stat(ref, &st) != 0) return -1;
    if (chmod(dst, st.st_mode & 07777) != 0) return -1;
    if (chown(dst, st.st_uid, st.st_gid) != 0) return -1;
    return 0;
}

/* 镜像到 $MODDIR/system；返回 2 没写到、1 无变化、0 有变化 */
int nm_mirror(void)
{
    if (!f_exists(g_overrides)) return 2;
    mkdir_p(g_run);

    char cur[MAXPATH + 32];
    snprintf(cur, sizeof cur, "%s/nm.cur", g_run);
    FILE *cl = fopen(cur, "w");
    if (!cl) return 2;

    /* 用显式栈遍历，避免在回调里再开文件句柄 */
    char stack[64][MAXPATH];
    int sp = 0;
    snprintf(stack[sp++], MAXPATH, "%s", g_overrides);
    int written = 0;
    while (sp > 0) {
        char dir[MAXPATH];
        snprintf(dir, sizeof dir, "%s", stack[--sp]);
        DIR *d = opendir(dir);
        if (!d) continue;
        struct dirent *de;
        while ((de = readdir(d))) {
            if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..")) continue;
            char q[MAXPATH + 96];
            snprintf(q, sizeof q, "%s/%s", dir, de->d_name);
            struct stat st;
            if (lstat(q, &st) != 0) continue;
            if (S_ISDIR(st.st_mode)) {
                if (sp < 64) snprintf(stack[sp++], MAXPATH, "%s", q);
                continue;
            }
            const char *rel = q + strlen(g_overrides);
            while (*rel == '/') rel++;
            char dst[MAXPATH + 96];
            snprintf(dst, sizeof dst, "%s/%s", g_nm_root, rel);
            mkdir_for(dst);
            /* 已存在时也按内容覆写：保住原有 inode 与已注入的规则 */
            if (copy_file(q, dst) != 0 || !f_exists(dst)) continue;
            char real[MAXPATH + 96];
            snprintf(real, sizeof real, "%s/%s", g_sys, rel);
            if (f_exists(real)) {
                perm_copy(real, dst);
                ctx_copy(real, dst);
            }
            fprintf(cl, "%s\n", rel);
            written++;
        }
        closedir(d);
    }
    fclose(cl);

    if (written == 0) {
        /* 一个覆盖文件都没产出：把上一轮的镜像目录和清单一起清掉 */
        int dirty = 0;
        if (f_exists(g_nm_root)) {
            int n = count_tree(g_nm_root);
            if (n > 0) dirty = 1;
        }
        if (f_size(g_nm_list) > 0) dirty = 1;
        if (dirty) {
            rm_rf(g_nm_root);
            unlink(g_nm_list);
            log_msg("I", "mount", "无覆盖文件，已清空 NoMount 镜像与清单");
        }
        return 2;
    }

    /* 清单里多出来的条目：镜像文件删掉，清单要重写 */
    int miss = 0;
    if (f_size(g_nm_list) > 0) {
        FILE *lf = fopen(g_nm_list, "r");
        if (lf) {
            char rel[MAXPATH + 64];
            while (fgets(rel, sizeof rel, lf)) {
                rel[strcspn(rel, "\r\n")] = 0;
                if (!rel[0] || strstr(rel, "..")) continue;
                int found = 0;
                FILE *cf = fopen(cur, "r");
                if (cf) {
                    char x[MAXPATH + 64];
                    while (fgets(x, sizeof x, cf)) {
                        x[strcspn(x, "\r\n")] = 0;
                        if (!strcmp(x, rel)) { found = 1; break; }
                    }
                    fclose(cf);
                }
                if (!found) {
                    char p[MAXPATH + 96];
                    snprintf(p, sizeof p, "%s/%s", g_nm_root, rel);
                    unlink(p);
                    miss = 1;
                }
            }
            fclose(lf);
        }
    }

    if (miss) {
        copy_file(cur, g_nm_list);
        return 0;
    }
    if (same_file(g_nm_list, cur)) return 1;
    copy_file(cur, g_nm_list);
    return 0;
}

/* 注入规则还在不在（内容没变 ≠ 规则还在） */
int nm_needs_inject(void)
{
    if (nm_bin() != 0) return 1;
    if (f_size(g_nm_list) <= 0) return 1;
    char rel[MAXPATH + 64] = "";
    read_line(g_nm_list, rel, sizeof rel);
    if (!rel[0] || strstr(rel, "..")) return 1;

    char out[4096] = "";
    char *av[] = { g_nm_path, "ls", NULL };
    if (run_cmd(av, 10, out, sizeof out) != 0) return 1;
    if (!out[0]) return 1;

    char want[MAXPATH + 64];
    snprintf(want, sizeof want, "/%s", rel);
    if (strstr(out, want)) return 0;
    return 1;
}

void nm_purge(void)
{
    int alive = nm_health();
    if (f_size(g_nm_list) > 0) {
        FILE *f = fopen(g_nm_list, "r");
        if (f) {
            char rel[MAXPATH + 64];
            while (fgets(rel, sizeof rel, f)) {
                rel[strcspn(rel, "\r\n")] = 0;
                if (!rel[0] || strstr(rel, "..")) continue;
                /* 规则活在内核里，删源文件不会让它消失；必须逐条 nm del */
                if (alive) {
                    char mrel[MAXPATH + 64];
                    snprintf(mrel, sizeof mrel, "/%s", rel);
                    char *av[] = { g_nm_path, "del", mrel, NULL };
                    run_cmd(av, 10, NULL, 0);
                }
                char p[MAXPATH + 96];
                snprintf(p, sizeof p, "%s/%s", g_nm_root, rel);
                unlink(p);
            }
            fclose(f);
        }
    }
    unlink(g_nm_list);
    log_msg("I", "mount", "已从 NoMount 撤下覆盖层");
}

/* nm.list 丢了但镜像目录还在：按镜像目录复原清单 */
int nm_adopt(void)
{
    if (!f_exists(g_nm_root)) return 0;
    if (f_size(g_nm_list) > 0) return 0;

    char cur[MAXPATH + 32];
    snprintf(cur, sizeof cur, "%s/nm.cur", g_run);
    mkdir_p(g_run);
    FILE *o = fopen(cur, "w");
    if (!o) return 0;

    char stack[64][MAXPATH];
    int sp = 0;
    snprintf(stack[sp++], MAXPATH, "%s", g_nm_root);
    int n = 0;
    while (sp > 0) {
        char dir[MAXPATH];
        snprintf(dir, sizeof dir, "%s", stack[--sp]);
        DIR *d = opendir(dir);
        if (!d) continue;
        struct dirent *de;
        while ((de = readdir(d))) {
            if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..")) continue;
            char q[MAXPATH + 96];
            snprintf(q, sizeof q, "%s/%s", dir, de->d_name);
            struct stat st;
            if (lstat(q, &st) != 0) continue;
            if (S_ISDIR(st.st_mode)) {
                if (sp < 64) snprintf(stack[sp++], MAXPATH, "%s", q);
                continue;
            }
            const char *rel = q + strlen(g_nm_root);
            while (*rel == '/') rel++;
            if (!rel[0] || strstr(rel, "..")) continue;
            fprintf(o, "%s\n", rel);
            n++;
        }
        closedir(d);
    }
    fclose(o);
    if (n == 0) return 0;
    if (copy_file(cur, g_nm_list) != 0) return 0;
    g_nm_ok = n;
    log_msg("W", "mount", "nm.list 丢失，已按镜像目录复原 %d 条", n);
    return 1;
}

/* --------------------------------------------------------------- 挂载状态 */

int mounts_root_ok(void)
{
    if (!f_exists(g_overrides)) return 0;
    FILE *f = fopen("/proc/self/mountinfo", "r");
    if (!f) return 0;
    char line[1600];
    size_t bl = strlen(g_overrides);
    int hit = 0;
    while (fgets(line, sizeof line, f)) {
        /* 1 id 2 parent 3 maj:min 4 root 5 mountpoint */
        char *p = line;
        int col = 1;
        while (*p && col < 4) {
            while (*p && *p != ' ') p++;
            while (*p == ' ') p++;
            col++;
        }
        if (col == 4 && !strncmp(p, g_overrides, bl)) { hit = 1; break; }
    }
    fclose(f);
    return hit;
}

int mounted_mp(const char *mp)
{
    FILE *f = fopen("/proc/mounts", "r");
    if (!f) return 0;
    char line[1200];
    int hit = 0;
    while (fgets(line, sizeof line, f)) {
        char *sp = strchr(line, ' ');
        if (!sp) continue;
        char *p = sp + 1;
        char *e = strchr(p, ' ');
        if (!e) continue;
        *e = 0;
        if (!strcmp(p, mp)) { hit = 1; break; }
    }
    fclose(f);
    return hit;
}

/* 0=yes 1=partial 2=no */
int overrides_state(const char **why, int *hit, int *all)
{
    *why = "";
    *hit = 0;
    *all = 0;
    if (g_c.overrides_off) { *why = "配置改写已关闭"; return 2; }

    if (nm_active()) {
        if (f_size(g_nm_list) > 0 && f_exists(g_nm_root)) {
            *all = count_lines(g_nm_list);
            *hit = *all;
            *why = "元模块接管";
            return 0;
        }
        int n = f_exists(g_nm_root) ? count_tree(g_nm_root) : -1;
        *all = n > 0 ? n : 0;
        if (!f_exists(g_nm_root))
            *why = "NoMount 已启用，但镜像目录不存在（覆盖层没生成）";
        else if (*all == 0)
            *why = "NoMount 已启用，镜像目录为空且 nm.list 为空（覆盖层没生成）";
        else
            *why = "NoMount 已启用，镜像有文件但 nm.list 为空（清单丢了）";
        return 2;
    }

    if (f_size(g_mounts) <= 0) { *why = "mounts.list 为空"; return 2; }
    *all = count_lines(g_mounts);

    FILE *f = fopen(g_mounts, "r");
    if (f) {
        char b[MAXPATH + 64];
        while (fgets(b, sizeof b, f)) {
            b[strcspn(b, "\r\n")] = 0;
            if (!b[0]) continue;
            if (mounted_mp(b)) (*hit)++;
        }
        fclose(f);
    }
    if (*all > 0 && *hit >= *all) { *why = "全部挂上"; return 0; }
    if (*hit > 0) { *why = "部分挂载"; return 1; }
    if (mounts_root_ok()) {
        *why = "mounts.list 对不上，但 mountinfo 里有本模块的挂载源";
        *hit = 1;
        return 1;
    }
    *why = "没有本模块的挂载";
    return 2;
}

/* --------------------------------------------------------------- 卸载覆盖层 */

/* mountinfo 的 root（第 4 列）是「源文件在它所在文件系统内的路径」，不含挂载点。
 * /data 是独立分区时，/data/adb/modules/quickcharge/x 的 root 是 /adb/modules/quickcharge/x。
 * 两套形态都要认：只认完整路径的话，真机上按来源匹配会全部落空。 */
static int root_is_ours(const char *root)
{
    const char *dirs[3] = { g_moddir, g_backup, g_overrides };
    for (int i = 0; i < 3; i++) {
        const char *d = dirs[i];
        if (!d || !d[0]) continue;
        size_t l = strlen(d);
        while (l > 0 && d[l - 1] == '/') l--;
        if (!strncmp(root, d, l) && (root[l] == '/' || root[l] == 0)) return 1;
        if (!strncmp(d, "/data/", 6)) {
            const char *alt = d + 5;   /* "/adb/modules/..." */
            l = strlen(alt);
            while (l > 0 && alt[l - 1] == '/') l--;
            if (!strncmp(root, alt, l) && (root[l] == '/' || root[l] == 0)) return 1;
        }
    }
    return 0;
}

void umount_module_mounts(void)
{
    FILE *f = fopen("/proc/self/mountinfo", "r");
    if (!f) return;
    char line[1600];
    char mp[1024], root[1024];
    while (fgets(line, sizeof line, f)) {
        /* mountpoint 第 5 列，root 第 4 列 */
        if (sscanf(line, "%*d %*d %*s %1023s %1023s", root, mp) != 2) continue;
        if (root_is_ours(root)) umount2(mp, MNT_DETACH);
    }
    fclose(f);
}

/* 挂载点是不是本模块建立的：bind mount 的 root（mountinfo 第 4 列）就是源文件，
 * 落在模块目录/备份目录/覆盖层目录下才算。按路径兜底卸载以前不看来源，
 * 别的模块对同一个配置文件做的 bind 会被一起卸掉。 */
static int mp_owned(const char *mp)
{
    FILE *f = fopen("/proc/self/mountinfo", "r");
    if (!f) return 0;
    char line[1600], root[1024], m[1024];
    int ok = 0;
    while (fgets(line, sizeof line, f)) {
        if (sscanf(line, "%*d %*d %*s %1023s %1023s", root, m) != 2) continue;
        if (strcmp(m, mp)) continue;
        ok = root_is_ours(root);
        break;
    }
    fclose(f);
    return ok;
}

void umount_overrides(int purge)
{
    umount_module_mounts();
    /* mounts.list 里的 + 覆盖层目录里每一个路径（只卸真的挂着的） */
    char list[256][MAXPATH];
    int n = 0;
    FILE *f = fopen(g_mounts, "r");
    if (f) {
        char b[MAXPATH + 64];
        while (fgets(b, sizeof b, f) && n < 256) {
            b[strcspn(b, "\r\n")] = 0;
            if (!b[0]) continue;
            int dup = 0;
            for (int i = 0; i < n; i++) if (!strcmp(list[i], b)) { dup = 1; break; }
            if (!dup) snprintf(list[n++], MAXPATH, "%s", b);
        }
        fclose(f);
    }
    if (f_exists(g_overrides)) {
        char stack[64][MAXPATH];
        int sp = 0;
        snprintf(stack[sp++], MAXPATH, "%s", g_overrides);
        while (sp > 0) {
            char dir[MAXPATH];
            snprintf(dir, sizeof dir, "%s", stack[--sp]);
            DIR *d = opendir(dir);
            if (!d) continue;
            struct dirent *de;
            while ((de = readdir(d))) {
                if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..")) continue;
                char q[MAXPATH + 96];
                snprintf(q, sizeof q, "%s/%s", dir, de->d_name);
                struct stat st;
                if (lstat(q, &st) != 0) continue;
                if (S_ISDIR(st.st_mode)) {
                    if (sp < 64) snprintf(stack[sp++], MAXPATH, "%s", q);
                    continue;
                }
                const char *rel = q + strlen(g_overrides);
                while (*rel == '/') rel++;
                char dst[MAXPATH + 160];
                snprintf(dst, sizeof dst, "%s/%s", g_sys, rel);
                if (mounted_mp(dst) && n < 256) {
                    int dup = 0;
                    for (int i = 0; i < n; i++) if (!strcmp(list[i], dst)) { dup = 1; break; }
                    if (!dup) snprintf(list[n++], MAXPATH, "%s", dst);
                }
            }
            closedir(d);
        }
    }

    for (int i = 0; i < n; i++) {
        if (!mounted_mp(list[i])) continue;
        /* 来源不是本模块就跳过：可能是别的模块/系统自己 bind 的 */
        if (!mp_owned(list[i])) continue;
        if (umount2(list[i], MNT_DETACH) != 0)
            umount2(list[i], 0);
    }

    /* 复检：还挂着的写回清单，等下次重试 */
    char left[4096] = "";
    int ln = 0;
    for (int i = 0; i < n; i++) {
        if (!mounted_mp(list[i])) continue;
        if (!ln) unlink(g_mounts);
        FILE *o = fopen(g_mounts, "a");
        if (o) { fprintf(o, "%s\n", list[i]); fclose(o); }
        size_t l = strlen(left);
        snprintf(left + l, sizeof left - l, "%s ", list[i]);
        ln++;
    }
    if (ln) {
        log_msg("W", "mount", "%d 条未卸净（%s），清单已保留待下次重试", ln, left);
    } else {
        unlink(g_mounts);
        if (!nm_active()) log_msg("I", "mount", "配置覆盖已全部卸载");
    }

    if (purge) nm_purge();
}

/* --------------------------------------------------------------- 挂载 */

int mount_overrides(void)
{
    if (g_c.overrides_off) {
        umount_overrides(0);
        log_msg("I", "mount", "配置改写已关闭(overrides off)，不挂载");
        return 0;
    }
    if (!f_exists(g_overrides)) return 1;

    long total = ovr_count();

    /* 产物为空时以前会一路落到 bind 分支，打一条「累计 0/0 条」——看起来像挂载成功 */
    if (total == 0) {
        unlink(g_mounts);
        if (f_exists(g_built) || f_size(g_nm_list) > 0 || f_exists(g_nm_root)) {
            if (ovr_rebuild_guard()) {
                log_msg("W", "mount", "覆盖层产物为 0（%s 为空），重建覆盖层", g_overrides);
                build_overrides();
                total = ovr_count();
            }
        }
        if (total == 0) {
            if (nm_adopt()) {
                if (nm_reload() == 0)
                    log_msg("I", "mount", "覆盖层为空，沿用 NoMount 现有镜像 %d 个文件", g_nm_ok);
                else
                    log_msg("W", "mount", "沿用 NoMount 镜像失败（%s）", g_nm_why);
                return 0;
            }
            log_msg("W", "mount", "没有可覆盖的配置（源文件缺失或本机无对应配置），温度伪装不受影响");
            return 0;
        }
        log_msg("I", "mount", "覆盖层已重建，产物 %ld 个", total);
    }

    if (nm_active()) {
        int r = nm_mirror();
        if (r == 1) {
            unlink(g_mounts);
            if (nm_needs_inject()) {
                if (nm_reload() == 0)
                    log_msg("I", "mount", "NoMount 规则缺失，已补注入 %d 个文件，无挂载", g_nm_ok);
                else
                    log_msg("W", "mount", "NoMount 规则缺失且注入失败（%s）：面板能开就点一次「热加载」，面板卡住就重启手机", g_nm_why);
            } else {
                log_msg("I", "mount", "已交给 NoMount（内容原地更新，无挂载）");
            }
            return 0;
        }
        if (r == 0) {
            unlink(g_mounts);
            if (nm_reload() == 0)
                log_msg("I", "mount", "已交给 NoMount 注入，%d 个文件，无挂载", g_nm_ok);
            else
                log_msg("W", "mount", "NoMount 注入失败（%s）：面板能开就点一次「热加载」，面板卡住就重启手机", g_nm_why);
            return 0;
        }
        if (total > 0) log_msg("W", "mount", "NoMount 镜像写入失败，退回 bind mount");
    }

    if (mm_dir()) {
        const char *mn = mm_name();
        int r = nm_mirror();
        if (r == 2) {
            if (total > 0) log_msg("W", "mount", "%s 镜像写入失败，退回 bind mount", mn);
        } else {
            unlink(g_mounts);
            log_msg("I", "mount", "已交给 %s，system/ 下 %d 个文件，开机挂载",
                    mn, count_lines(g_nm_list));
            return 0;
        }
    }

    umount_overrides(0);
    char chgfail[MAXPATH + 32];
    snprintf(chgfail, sizeof chgfail, "%s/chcon.fail", g_run);
    unlink(chgfail);

    int nchg = 0, nmount = 0;
    char stack[64][MAXPATH];
    int sp = 0;
    snprintf(stack[sp++], MAXPATH, "%s", g_overrides);
    while (sp > 0) {
        char dir[MAXPATH];
        snprintf(dir, sizeof dir, "%s", stack[--sp]);
        DIR *d = opendir(dir);
        if (!d) continue;
        struct dirent *de;
        while ((de = readdir(d))) {
            if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..")) continue;
            char q[MAXPATH + 96];
            snprintf(q, sizeof q, "%s/%s", dir, de->d_name);
            struct stat st;
            if (lstat(q, &st) != 0) continue;
            if (S_ISDIR(st.st_mode)) {
                if (sp < 64) snprintf(stack[sp++], MAXPATH, "%s", q);
                continue;
            }
            const char *rel = q + strlen(g_overrides);
            while (*rel == '/') rel++;
            char dst[MAXPATH + 160];
            snprintf(dst, sizeof dst, "%s/%s", g_sys, rel);
            if (!f_exists(dst)) continue;
            perm_copy(dst, q);
            if (ctx_copy(dst, q) != 0) {
                nchg++;
                FILE *cf = fopen(chgfail, "a");
                if (cf) { fprintf(cf, "%s\n", dst); fclose(cf); }
            }
            umount2(dst, MNT_DETACH);
            if (mount(q, dst, NULL, MS_BIND, NULL) == 0) {
                nmount++;
                FILE *o = fopen(g_mounts, "a");
                if (o) { fprintf(o, "%s\n", dst); fclose(o); }
            } else {
                log_msg("E", "mount", "挂载失败: %s", dst);
            }
        }
        closedir(d);
    }

    int nu = count_uniq(g_mounts);
    if (nchg > 0)
        log_msg("W", "mount", "%d/%ld 个文件 chcon 失败（清单: %s）", nchg, total, chgfail);
    log_msg("I", "mount", "配置覆盖已挂载，累计 %d/%ld 条", nu, total);
    (void)nmount;
    return 0;
}

/* 开机阶段没挂上时自动补一次，不必让用户去面板点「重挂」 */
void mount_watch(void)
{
    if (g_c.overrides_off) return;

    /* 安全模式是 post-fs-data 的结论（连续开机没跑完，主动跳过挂载） */
    char pf[MAXPATH + 32];
    snprintf(pf, sizeof pf, "%s/phase.pfs", g_data);
    FILE *f = fopen(pf, "r");
    if (f) {
        char b[256];
        while (fgets(b, sizeof b, f)) {
            if (strstr(b, "step=safe-mode")) { fclose(f); return; }
        }
        fclose(f);
    }

    char hold[MAXPATH + 32], stf[MAXPATH + 32];
    snprintf(hold, sizeof hold, "%s/mw.hold", g_run);
    if (f_exists(hold)) return;

    const char *why = "";
    int hit = 0, all = 0;
    if (overrides_state(&why, &hit, &all) == 0) {
        unlink(hold);
        snprintf(stf, sizeof stf, "%s/mw.state", g_run);
        unlink(stf);
        return;
    }

    if (!f_exists(g_built) && f_size(g_nm_list) <= 0 && !f_exists(g_nm_root) &&
        f_size(g_mounts) <= 0)
        return;

    snprintf(stf, sizeof stf, "%s/mw.state", g_run);
    long last = 0, n = 0;
    f = fopen(stf, "r");
    if (f) {
        if (fscanf(f, "%ld %ld", &last, &n) != 2) { last = 0; n = 0; }
        fclose(f);
    }
    long now = up_ticks();
    long gap;
    switch (n) {
    case 0: gap = 60; break;
    case 1: gap = 180; break;
    case 2: gap = 600; break;
    default: return;
    }
    if (now - last < gap) return;

    if (nm_active() && !nm_health()) {
        /* 开机早期 NoMount 的 daemon 可能还没起来，一次不应答不能判死 */
        if (now < 180) {
            log_msg("I", "mount", "NoMount 尚未就绪（%s），稍后重试", g_nm_why);
            return;
        }
        write_str(hold, "1\n");
        log_msg("W", "mount", "NoMount 无响应（%s），已暂停自动补挂（本次开机不再重试）", g_nm_why);
        return;
    }

    n++;
    {
        char b[64];
        snprintf(b, sizeof b, "%ld %ld\n", now, n);
        write_str(stf, b);
    }
    mount_overrides();
    if (overrides_state(&why, &hit, &all) == 0) {
        unlink(stf);
        unlink(hold);
        log_msg("I", "mount", "覆盖层已自动补挂（第 %ld 次尝试）", n);
        sync_desc();
    } else {
        log_msg("W", "mount", "覆盖层仍未生效（%s），第 %ld 次尝试", why, n);
    }
}

/* ------------------------------------------------------------ 覆盖层 applet */

int app_cfg(void)
{
    printf("生成目录  %s（%ld 个文件）\n", g_overrides, ovr_count());
    printf("镜像目录  %s（%s）\n", g_nm_root, f_exists(g_nm_root) ? "存在" : "不存在");
    printf("清单      nm.list %d 条 · mounts.list %d 条\n",
           count_lines(g_nm_list), count_uniq(g_mounts));
    if (f_exists(g_built)) {
        char b[256] = "";
        read_line(g_built, b, sizeof b);
        printf("指纹      %s\n", b[0] ? b : "空");
    } else {
        printf("指纹      未生成\n");
    }

    const char *why = "";
    int hit = 0, all = 0;
    int st = overrides_state(&why, &hit, &all);
    const char *name = st == 0 ? "全部生效" : st == 1 ? "部分生效" : "未生效";
    printf("状态      %s（%s", name, why);
    if (all > 0) printf("，%d/%d", hit, all);
    printf("）\n");

    if (nm_active()) {
        if (nm_bin() == 0)
            printf("NoMount   %s（%s）\n", g_nm_path, nm_health() ? "应答正常" : "无响应");
        else
            printf("NoMount   在位，但找不到 nm 命令\n");
    } else if (mm_dir()) {
        printf("元模块    %s\n", mm_name());
    } else {
        printf("元模块    没有（走 bind mount）\n");
    }
    printf("备份      %s\n", g_backup);
    return 0;
}

int app_mount_cmd(void)
{
    mount_overrides();
    const char *why = "";
    int hit = 0, all = 0;
    int st = overrides_state(&why, &hit, &all);
    printf("%s（%s）\n", st == 0 ? "已生效" : st == 1 ? "部分生效" : "未生效", why);
    return st == 0 ? 0 : 1;
}

int app_umount_cmd(void)
{
    umount_overrides(1);
    printf("已卸载并撤下注入\n");
    return 0;
}

int app_rebuild_cmd(void)
{
    umount_overrides(0);
    build_overrides();
    mount_overrides();
    const char *why = "";
    int hit = 0, all = 0;
    int st = overrides_state(&why, &hit, &all);
    printf("%s（%s，产物 %ld 个）\n",
           st == 0 ? "已生效" : st == 1 ? "部分生效" : "未生效", why, ovr_count());
    return st == 0 ? 0 : 1;
}

int app_ovr(int argc, char **argv)
{
    const char *v = argc > 2 ? argv[2] : "";
    if (!strcmp(v, "on") || !strcmp(v, "1")) {
        state_set("overrides_off", "0");
        state_set("overrides_manual", "1");
        g_c.overrides_off = 0;
        build_overrides();
        mount_overrides();
        printf("配置改写 -> 开启（已重新生成并挂载）\n");
        return 0;
    }
    if (!strcmp(v, "off") || !strcmp(v, "0")) {
        state_set("overrides_off", "1");
        state_set("overrides_manual", "1");
        g_c.overrides_off = 1;
        umount_overrides(0);
        printf("配置改写 -> 关闭（覆盖层已卸下，温度伪装照常）\n");
        return 0;
    }
    printf("用法: ovr on|off\n");
    return 1;
}

int ovp_warn_mv(void)
{
    int v = g_c.ovp_mv;
    if (v < 4300 || v > 4650) v = OVP_WARN_DEF;
    return v;
}

int app_boost(int argc, char **argv)
{
    const char *v = argc > 2 ? argv[2] : "";
    char *e = NULL;
    long n;

    if (!*v || !strcmp(v, "on") || !strcmp(v, "1")) {
        state_set("boost", "1");
        state_set("boost_ma", "0");
        g_c.boost = 1;
        g_c.boost_ma = 0;
        unlink(g_boost_lock);
        unlink(g_boost_tgt);
        printf("功率助推 -> 开启（自动爬坡）\n");
        return 0;
    }
    if (!strcmp(v, "off") || !strcmp(v, "0")) {
        state_set("boost", "0");
        state_set("boost_ma", "0");
        g_c.boost = 0;
        g_c.boost_ma = 0;
        /* 走完整复位：只删目标文件会把我们写进去的 FCC 留在节点上 */
        boost_reset();
        printf("功率助推 -> 关闭\n");
        return 0;
    }
    n = strtol(v, &e, 10);
    if (e == v || *e || n < 2500 || n > 12000) {
        printf("用法: boost on|off|2500-12000\n");
        return 1;
    }
    state_set("boost", "1");
    state_set("boost_ma", v);
    g_c.boost = 1;
    g_c.boost_ma = (int)n;
    unlink(g_boost_lock);
    printf("功率助推 -> 固定 %ldmA（每 2 秒压一次，拔线交还）\n", n);
    return 0;
}

int app_ovp(int argc, char **argv)
{
    const char *v = argc > 2 ? argv[2] : "";
    char *e = NULL;
    long n;

    if (!*v || !strcmp(v, "on") || !strcmp(v, "1")) {
        state_set("ovp_guard", "1");
        g_c.ovp_guard = 1;
        unlink(g_ovp_hold);
        printf("电压红线 -> 开启（%dmV 连两拍 / 4610mV 单拍）\n", ovp_warn_mv());
        return 0;
    }
    if (!strcmp(v, "off") || !strcmp(v, "0")) {
        state_set("ovp_guard", "0");
        g_c.ovp_guard = 0;
        unlink(g_ovp_hold);
        printf("电压红线 -> 关闭\n");
        return 0;
    }
    n = strtol(v, &e, 10);
    if (e == v || *e || n < 4300 || n > 4650) {
        printf("用法: ovp on|off|4300-4650\n");
        return 1;
    }
    state_set("ovp_guard", "1");
    g_c.ovp_guard = 1;
    state_set("ovp_mv", v);
    g_c.ovp_mv = (int)n;
    printf("电压红线 -> %ldmV 连两拍（硬线固定 4610mV）\n", n);
    return 0;
}

/* ======================================================= 设置类 applet */
/* 对位 sd_set_temp / sd_set_scope / sd_set_batt / sd_set_pscale 等。
 * 输出与 shell 版逐字一致，WebUI 只看第一行，多行是给人看的提醒。 */

void ensure_daemon(void)
{
    const char *nd = getenv("SD_NO_DAEMON");
    if (nd && *nd) return;
    if (daemon_pid() > 0) { daemon_kick(); return; }

    pid_t p = fork();
    if (p < 0) return;
    if (p == 0) {
        /* 命令行上下文没有终端：把三个标准流都接到 /dev/null，
         * 否则守护的日志会混进命令输出，WebUI 解析 json 会失败。 */
        int fd = open("/dev/null", O_RDWR);
        if (fd >= 0) { dup2(fd, 0); dup2(fd, 1); dup2(fd, 2); if (fd > 2) close(fd); }
        execl("/proc/self/exe", "qcmon", (char *)NULL);
        _exit(127);
    }
}

void daemon_stop(void)
{
    long pid = daemon_pid();
    if (pid > 0) {
        kill((pid_t)pid, SIGTERM);
        for (int i = 0; i < 30 && pid_alive(pid); i++) usleep(100000);
        if (pid_alive(pid)) kill((pid_t)pid, SIGKILL);
    }
    char p[MAXPATH + 32];
    snprintf(p, sizeof p, "%s/daemon.lock", g_run);
    rm_rf(p);
    snprintf(p, sizeof p, "%s/daemon.pid", g_run);
    unlink(p);
    snprintf(p, sizeof p, "%s/launch.pid", g_run);
    unlink(p);
}

int set_temp(const char *mode, const char *ts)
{
    int t;
    if (ts && *ts) {
        char *e = NULL;
        long v = strtol(ts, &e, 10);
        t = (e && *e == 0) ? (int)v : 30;
    } else {
        t = g_c.shell_temp >= 20 ? g_c.shell_temp : 30;
    }
    if (t < 20 || t > 33) {
        printf("壳温需在 20~33℃ 之间，已改用 30℃\n");
        t = 30;
    }

    if (!strcmp(mode, "off")) {
        shell_emul(0);
        state_set("temp_mode", "off");
        state_set("off_manual", "1");
        conf_load();
        log_msg("I", "cmd", "温度模式 → off");
        printf("温度模式 -> off\n");
    } else if (!strcmp(mode, "static")) {
        char b[8];
        snprintf(b, sizeof b, "%d", t);
        state_set("shell_temp", b);
        if (ts && *ts) state_set("shell_temp_manual", "1");
        state_set("temp_mode", "static");
        state_set("off_manual", "0");
        conf_load();
        shell_emul_reset();
        shell_emul(t);
        log_msg("I", "cmd", "温度模式 → static %d℃", t);
        printf("温度模式 -> static %d℃\n", t);
    } else if (!strcmp(mode, "charge")) {
        state_set("temp_mode", "charge");
        state_set("off_manual", "0");
        conf_load();
        char st[24] = "";
        batt_status(st, sizeof st);
        if (!strcmp(st, "Charging") || !strcmp(st, "Full")) shell_emul(t);
        else shell_emul(0);
        log_msg("I", "cmd", "温度模式 → charge");
        printf("温度模式 -> charge（插电即写，不设电量阈值）\n");
    } else {
        printf("未知模式: %s（可选 off|static|charge）\n", mode);
        return 1;
    }
    ensure_daemon();
    return 0;
}

int set_scope(int scope, const char *v)
{
    const char *label = scope == SC_CORE ? "核心" : "非核心";
    const char *key = scope == SC_CORE ? "core_temp" : "noncore_temp";
    if (!v || !*v) v = "off";

    if (!strcmp(v, "off") || !strcmp(v, "0")) {
        spoof_clear_scope(scope);
        state_set(key, "off");
        conf_load();
        unlink(g_spoof_flag);
        log_msg("I", "cmd", "%s 伪装 → off", label);
        printf("%s 伪装 -> 关闭\n", label);
        return 0;
    }

    char *e = NULL;
    long t = strtol(v, &e, 10);
    if (!e || *e || t < 20 || t > 100) {
        printf("温度需为 20~100 的整数，收到: %s\n", v);
        return 1;
    }
    /* 先落盘：命令上下文读不到温区时，守护起来后要靠 state 恢复 */
    state_set(key, v);
    conf_load();

    if (spoof_apply(scope, (int)t, 0) == 0) {
        unlink(g_spoof_flag);
        log_msg("I", "cmd", "%s 伪装 → %ld℃", label, t);
        printf("%s 伪装 -> %ld℃\n", label, t);
        if (scope == SC_CORE)
            printf("  提醒：核心温区写得越高，整机越早降频；充电功率可能被一起压。\n");
        return 0;
    }

    if (g_zn == 0) {
        write_str(g_spoof_flag, "1\n");
        log_msg("I", "cmd", "%s 伪装 → %ld℃（待守护应用，本通道读不到温度节点）", label, t);
        printf("%s 伪装 -> %ld℃（当前通道读不到温度节点，已交给守护应用）\n", label, t);
        return 0;
    }
    int zn = g_zn;
    printf("全表判定: qcmon zones\n");
    printf("%s 伪装失败：本机 %d 个温区里没有该类型，或内核禁止 bind mount\n", label, zn);
    return 1;
}

/* batt_spoof 在覆盖层指纹里（决定 SkinTemperatureNode 指向谁），
 * 只改 state 不重建的话要等下次开机配置才跟着变。 */
void rebuild_after_batt(void)
{
    if (g_c.overrides_off) return;
    umount_overrides(0);
    unlink(g_built);
    build_overrides();
    mount_overrides();
}

int set_batt(const char *v)
{
    if (!v || !*v) v = "off";

    if (!strcmp(v, "off") || !strcmp(v, "0")) {
        state_set("batt_spoof", "off");
        conf_load();
        batt_sp_off();
        rebuild_after_batt();
        log_msg("I", "cmd", "电池 NTC 伪装 → 关闭");
        printf("电池 NTC 伪装 -> 关闭（电池温度恢复真实）\n");
        return 0;
    }

    char *e = NULL;
    long t = strtol(v, &e, 10);
    if (!e || *e) { printf("用法: batt off|20-45\n"); return 1; }
    if (t < 20 || t > 45) {
        printf("电池伪装只能设 20-45℃（超出范围拒绝写入）\n");
        return 1;
    }

    int real = batt_temp_ps();
    state_set("batt_spoof", v);
    conf_load();
    if (spoof_apply(SC_BATT, (int)t, 0) == 0) {
        log_msg("I", "cmd", "电池 NTC 伪装 → %ld℃（真实 %d℃）", t, real);
        if (real > -100) printf("电池 NTC 伪装 -> %ld℃（真实 %d℃；不按温度撤销）\n", t, real);
        else             printf("电池 NTC 伪装 -> %ld℃（不按温度撤销）\n", t);
        printf("  注意：系统读到的电池温度被钉在 %ld℃，与真实温度不一致；\n", t);
        printf("        按温区判档的策略会据此重新算电流，功率可能跟着抖。\n");
        rebuild_after_batt();
        return 0;
    }
    printf("电池伪装写入失败：本机电池温区没有可挂载的 temp 节点\n");
    state_set("batt_spoof", "off");
    conf_load();
    return 1;
}

int set_pscale(const char *v)
{
    char *e = NULL;
    long t = v ? strtol(v, &e, 10) : 0;
    if (!v || !e || *e || t < 50 || t > 200) {
        printf("校准值需为 50~200 的整数\n");
        return 1;
    }
    state_set("power_scale", v);
    conf_load();
    log_msg("I", "cmd", "电流校准 → %ld%%", t);
    printf("电流校准 -> %ld%%（100 为原始读数）\n", t);
    return 0;
}

int set_base(const char *v)
{
    char *e = NULL;
    long t = v ? strtol(v, &e, 10) : 0;
    if (!v || !e || *e || t < 20 || t > 33) {
        printf("伪装温度需为 20~33 的整数\n");
        return 1;
    }
    char b[8];
    snprintf(b, sizeof b, "%ld", t);
    state_set("shell_temp", b);
    /* 手改标记：升级迁移只改「从没被用户动过」的值 */
    state_set("shell_temp_manual", "1");
    conf_load();
    printf("伪装温度 -> %ld℃\n", t);
    return 0;
}

int set_unlock(const char *v)
{
    if (!v || !*v) v = "on";
    if (!strcmp(v, "on") || !strcmp(v, "1")) {
        state_set("chg_unlock", "1");
        conf_load();
        unlock_tick();
        printf("阶梯解锁 -> 开启（写 0 解除 HAL 限流；不按温度撤销）\n");
        printf("原值备份在 %s；unlock off 还原\n", g_unlock_orig);
        return 0;
    }
    if (!strcmp(v, "off") || !strcmp(v, "0")) {
        state_set("chg_unlock", "0");
        conf_load();
        unlock_restore();
        printf("阶梯解锁 -> 关闭（已还原原值）\n");
        return 0;
    }
    printf("用法: unlock on|off\n");
    return 1;
}

int set_cool(const char *v)
{
    if (!v || !*v) v = "on";
    if (!strcmp(v, "on") || !strcmp(v, "1")) {
        state_set("cool_unlock", "1");
        conf_load();
        unlink(g_cool_bad);
        printf("降流解锁 -> 开启（cool_down>0 时写 0，20 秒复查，没效果自动回退）\n");
        printf("原值备份在 %s；cool off 还原\n", g_cool_orig);
        return 0;
    }
    if (!strcmp(v, "off") || !strcmp(v, "0")) {
        state_set("cool_unlock", "0");
        conf_load();
        cool_restore();
        printf("降流解锁 -> 关闭（已还原原值）\n");
        return 0;
    }
    printf("用法: cool on|off\n");
    return 1;
}

int set_cells(const char *v)
{
    if (!v || !*v) v = "auto";
    if (strcmp(v, "auto") && strcmp(v, "1") && strcmp(v, "2")) {
        printf("用法: cells auto|1|2\n");
        return 1;
    }
    state_set("cells_mode", v);
    conf_load();
    printf("电芯数: %s（auto=按 bcc_parms 自动判断）\n", v);
    return 0;
}

int set_level(const char *v)
{
    if (!v || !*v) v = "on";
    if (!strcmp(v, "off") || !strcmp(v, "0")) {
        state_set("log_level", "0");
        conf_load();
        printf("诊断日志 -> 关闭\n");
        return 0;
    }
    if (!strcmp(v, "on") || !strcmp(v, "1") || !strcmp(v, "2")) {
        state_set("log_level", "2");
        conf_load();
        printf("诊断日志 -> 开启（详细）\n");
        return 0;
    }
    printf("用法: level on|off\n");
    return 1;
}

