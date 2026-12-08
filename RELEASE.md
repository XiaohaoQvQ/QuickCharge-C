# 3.3.8-c

> 与 shell 版 `3.2.34` 同源：守护脱离 WebUI 的 cgroup。shell 3023401 / C 3030800。

## KSU 后台一删，守护跟着消失

日志能对上：守护突然没了，**没有 `收到 TERM`**——是被整组收掉，紧接着下次刷新又拉起一个新的。

### 原因

守护从 WebUI 拉起时走 `setsid`。`setsid` 只换 **session**，不换 **cgroup**。
Android 的进程组由 cgroup 管（`/sys/fs/cgroup/uid_0/pid_<pid>/`），
KSU 退出时按 cgroup 整组清理，新 session 也在里面。

### 改动

**C 侧**（`panel.c` 新增 `daemon_detach_env()`，`main.c` 在守护启动前调用）：

1. `/proc/self/oom_score_adj` 写 `-1000`
2. 读 `/proc/self/cgroup`，退到上一层 `cgroup.procs`
3. 两步都允许失败，不影响启动

**shell 侧**（`service.sh` 的 `sd_daemon` 开头）同样两件事；
另外 `sd_daemon_launch` 的 `setsid` 改成按绝对路径查找——WebUI 的 PATH 很窄，
`command -v setsid` 找不到时会退到 `nohup`，而 `nohup` 不换进程组。

### 启动日志多一个字段

```
I [daemon] 守护启动 pid=1234 cgroup=/uid_0/pid_1234
```

### 局限

cgroup v2 的 **no internal process** 规则可能让第 2 步写入失败
（`/uid_0` 有子组且启用了控制器时不允许直接放进程）。
那种情况下从 WebUI 重启的守护仍会被收；**开机启动的那份不受影响**，
它由 `service.sh` 从 magiskd/ksud 上下文拉起，本来就不在 WebUI 的 pid 组里。

装完从面板点一次「重启守护」，看日志那行 `cgroup=` 是否退到上一层，就能判断有没有生效。

**版本：3.3.8-c / 3030800**
