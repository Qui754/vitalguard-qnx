/*
 * vg_supervisor - VitalGuard power manager, init and watchdog
 *
 * Power-on:  OFF -> BOOTING (load burned config, verify CRC-32)
 *            -> start alarm engine -> start + initialise sensors from config
 *            -> SELF-TEST (all sensors must report) -> MONITORING
 * Power-off: refused while a patient alarm is active unless forced; sensors
 *            stop first, alarm engine last.
 * Watchdog:  while MONITORING, a process that dies is restarted at once
 *            (SIGCHLD -> pulse -> waitpid -> posix_spawn). Five crashes of one
 *            process within a second each -> FAULT (no restart storm).
 *
 * Usage: vg_supervisor [-c config] [-o]     -o: start in OFF (wait for "vg_ctl on")
 *        vg_supervisor -w [-c config]       factory burn: write the config's CRC
 * Control: vg_ctl on | off [-f] | status
 *
 * SPDX-License-Identifier: MIT
 */
#include <errno.h>
#include <pthread.h>
#include <sched.h>
#include <signal.h>
#include <stdarg.h>
#include <spawn.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/dispatch.h>
#include <sys/neutrino.h>
#include <sys/syspage.h>
#include <sys/wait.h>
#include "vg_common.h"

extern char **environ;

#define PULSE_CHILD (_PULSE_CODE_MINAVAIL + 3)

typedef enum { ST_OFF, ST_BOOTING, ST_SELFTEST, ST_MONITORING, ST_SHUTDOWN, ST_FAULT } state_t;
static const char *const state_names[] = { "OFF", "BOOTING", "SELF-TEST", "MONITORING", "SHUTTING-DOWN", "FAULT" };

static state_t  state = ST_OFF;
static char     conf_path[160] = "./vitalguard.conf";
static uint64_t cps, t0;
static int      self_coid = -1, alarm_coid = -1;

static int power_off(int force, char *msg, size_t len);

static double now_s(void) { return (double)(ClockCycles() - t0) / (double)cps; }

static void slog(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void slog(const char *fmt, ...)
{
    va_list ap;
    printf("[%7.2fs] [supervisor] ", now_s());
    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);
    putchar('\n');
    fflush(stdout);
}

static void set_state(state_t s)
{
    if (s != state) slog("state %s -> %s", state_names[state], state_names[s]);
    state = s;
}

/* ------------------------------------------------------------ config ---- */

typedef struct { char key[32]; char val[96]; } kv_t;
static kv_t kv[64];
static int  nkv;

static uint32_t crc32_buf(const unsigned char *p, size_t n)
{
    uint32_t crc = 0xFFFFFFFFu;
    while (n--) {
        crc ^= *p++;
        for (int k = 0; k < 8; k++) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

static const char *cfg(const char *key, const char *def)
{
    for (int i = 0; i < nkv; i++) if (strcmp(kv[i].key, key) == 0) return kv[i].val;
    return def;
}
static int cfgi(const char *key, int def) { const char *v = cfg(key, NULL); return v ? atoi(v) : def; }

static size_t read_file(char *buf, size_t cap, char *err, size_t errlen)
{
    FILE *f = fopen(conf_path, "rb");
    if (f == NULL) { snprintf(err, errlen, "cannot open %s: %s", conf_path, strerror(errno)); return 0; }
    size_t n = fread(buf, 1, cap - 1, f);
    fclose(f);
    buf[n] = '\0';
    return n;
}

/* Load and verify. 0 = OK. */
static int load_config(char *err, size_t errlen)
{
    static char buf[8192];
    if (read_file(buf, sizeof buf, err, errlen) == 0) return -1;

    char *crcline = strstr(buf, "\ncrc32=");
    if (crcline == NULL) { snprintf(err, errlen, "no crc32 line: config was never burned"); return -1; }
    size_t body = (size_t)(crcline - buf) + 1;
    uint32_t want = (uint32_t)strtoul(crcline + 7, NULL, 16);
    uint32_t got = crc32_buf((const unsigned char *)buf, body);
    if (want != got) {
        snprintf(err, errlen, "CRC mismatch (stored %08X, computed %08X): config corrupted", want, got);
        return -1;
    }

    buf[body] = '\0';
    nkv = 0;
    char *save = NULL;
    for (char *line = strtok_r(buf, "\n", &save); line; line = strtok_r(NULL, "\n", &save)) {
        while (*line == ' ' || *line == '\t') line++;
        if (*line == '#' || *line == '\0' || *line == '\r') continue;
        char *eq = strchr(line, '=');
        if (eq == NULL || nkv >= 64) continue;
        *eq = '\0';
        char *val = eq + 1;
        size_t L = strlen(val);
        while (L && (val[L - 1] == '\r' || val[L - 1] == ' ')) val[--L] = '\0';
        snprintf(kv[nkv].key, sizeof kv[nkv].key, "%s", line);
        snprintf(kv[nkv].val, sizeof kv[nkv].val, "%s", val);
        nkv++;
    }

    if (cfgi("hr_high", 0) <= cfgi("hr_low", 0) || cfgi("bp_high", 0) <= cfgi("bp_low", 0) ||
        cfgi("spo2_low", 0) <= 0 || cfgi("period_ms", 0) <= 0 || cfgi("alarm_debounce", 0) <= 0) {
        snprintf(err, errlen, "config values out of range");
        return -1;
    }
    return 0;
}

/* Factory burn: (re)write the crc32 line. */
static int burn_config(void)
{
    static char buf[8192];
    char err[200];
    size_t n = read_file(buf, sizeof buf - 2, err, sizeof err);
    if (n == 0) { fprintf(stderr, "vg_supervisor: %s\n", err); return 1; }

    char *crcline = strstr(buf, "\ncrc32=");
    size_t body = crcline ? (size_t)(crcline - buf) + 1 : n;
    if (body > 0 && buf[body - 1] != '\n') buf[body++] = '\n';
    uint32_t crc = crc32_buf((const unsigned char *)buf, body);

    FILE *f = fopen(conf_path, "wb");
    if (f == NULL) { perror("vg_supervisor: write config"); return 1; }
    fwrite(buf, 1, body, f);
    fprintf(f, "crc32=%08X\n", crc);
    fclose(f);
    printf("vg_supervisor: burned %s (crc32=%08X)\n", conf_path, crc);
    return 0;
}

/* ---------------------------------------------------------- children ---- */

enum { C_ALARM, C_HR, C_SPO2, C_BP, NCHILD };
typedef struct {
    const char *name;
    pid_t       pid;
    int         restarts, rapid;
    uint64_t    last_restart;
    int         argc;
    char       *argv[24];
    char        arg[24][96];
} child_t;
static child_t ch[NCHILD] = { { .name = "alarm engine" }, { .name = "HR sensor" },
                              { .name = "SpO2 sensor" },  { .name = "BP sensor" } };

static void arg(child_t *c, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void arg(child_t *c, const char *fmt, ...)
{
    if (c->argc >= 23) return;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(c->arg[c->argc], sizeof c->arg[0], fmt, ap);
    va_end(ap);
    c->argv[c->argc] = c->arg[c->argc];
    c->argv[++c->argc] = NULL;
}

static void build_args(void)
{
    for (int i = 0; i < NCHILD; i++) ch[i].argc = 0;
    child_t *a = &ch[C_ALARM];
    arg(a, "./vg_alarm");
    arg(a, "-P"); arg(a, "%d", cfgi("prio_alarm", 50));
    arg(a, "-d"); arg(a, "%d", cfgi("deadline_us", 1000));
    arg(a, "-H"); arg(a, "%d", cfgi("hr_high", 120));
    arg(a, "-h"); arg(a, "%d", cfgi("hr_low", 40));
    arg(a, "-O"); arg(a, "%d", cfgi("spo2_low", 90));
    arg(a, "-B"); arg(a, "%d", cfgi("bp_high", 180));
    arg(a, "-b"); arg(a, "%d", cfgi("bp_low", 80));
    arg(a, "-n"); arg(a, "%d", cfgi("alarm_debounce", 3));

    static const char *const type[] = { NULL, "hr", "spo2", "bp" };
    static const char *const regs[] = { NULL, "ecg_regs", "ppg_regs", "bp_regs" };
    for (int i = C_HR; i <= C_BP; i++) {
        child_t *c = &ch[i];
        arg(c, "./vg_sensor");
        arg(c, "-t"); arg(c, "%s", type[i]);
        arg(c, "-p"); arg(c, "%d", cfgi("period_ms", 10));
        arg(c, "-P"); arg(c, "%d", cfgi("prio_sensor", 40));
        if (cfgi("adaptive_lead", 1)) arg(c, "-A");
        arg(c, "-R"); arg(c, "%s", cfg(regs[i], "default"));
    }
}

static int spawn_child(int i)
{
    pid_t pid;
    int rc = posix_spawn(&pid, ch[i].argv[0], NULL, NULL, ch[i].argv, environ);
    if (rc != 0) {
        slog("cannot start %s: %s", ch[i].name, strerror(rc));
        ch[i].pid = -1;
        return -1;
    }
    ch[i].pid = pid;
    return 0;
}

static int query_alarm(vg_status_reply_t *r)
{
    vg_status_msg_t m = { .type = VG_MSG_STATUS, .zero = 0 };
    for (int attempt = 0; attempt < 2; attempt++) {   /* 2nd try after an engine restart */
        if (alarm_coid == -1 && (alarm_coid = name_open(VG_SERVICE_NAME, 0)) == -1) return -1;
        if (MsgSend(alarm_coid, &m, sizeof m, r, sizeof *r) == 0) return 0;
        name_close(alarm_coid);
        alarm_coid = -1;
    }
    return -1;
}

/* SIGCHLD -> pulse to our own channel; the main loop does the real work. */
static void on_sigchld(int sig)
{
    (void)sig;
    if (self_coid != -1) MsgSendPulse(self_coid, -1, PULSE_CHILD, 0);
}

static void reap(void)
{
    int st;
    pid_t pid;
    while ((pid = waitpid(-1, &st, WNOHANG)) > 0) {
        for (int i = 0; i < NCHILD; i++) {
            if (ch[i].pid != pid) continue;
            ch[i].pid = -1;
            if (state != ST_MONITORING && state != ST_SELFTEST && state != ST_FAULT) break;

            uint64_t t = ClockCycles();
            slog("WATCHDOG: %s (pid %d) %s %d", ch[i].name, (int)pid,
                 WIFSIGNALED(st) ? "killed by signal" : "exited with", WIFSIGNALED(st) ? WTERMSIG(st) : WEXITSTATUS(st));
            ch[i].rapid = (ch[i].last_restart && (t - ch[i].last_restart) < cps) ? ch[i].rapid + 1 : 0;
            if (ch[i].rapid >= 5) {
                slog("WATCHDOG: %s keeps crashing, not restarting", ch[i].name);
                set_state(ST_FAULT);
                break;
            }
            if (spawn_child(i) == 0) {
                ch[i].restarts++;
                ch[i].last_restart = ClockCycles();
                slog("WATCHDOG: %s restarted as pid %d in %llu us (restart #%d)", ch[i].name, (int)ch[i].pid,
                     (unsigned long long)((ch[i].last_restart - t) * 1000000ULL / cps), ch[i].restarts);
            }
            break;
        }
    }
}

/* ------------------------------------------------------------ power ---- */

static int power_on(char *msg, size_t len)
{
    if (state == ST_MONITORING || state == ST_SELFTEST || state == ST_BOOTING) {
        snprintf(msg, len, "already on (%s)", state_names[state]);
        return 0;
    }
    if (state == ST_FAULT) { char m[64]; power_off(1, m, sizeof m); }   /* clean restart from FAULT */

    set_state(ST_BOOTING);
    char err[200];
    if (load_config(err, sizeof err) != 0) {
        slog("CONFIG ERROR: %s", err);
        set_state(ST_FAULT);
        snprintf(msg, len, "FAULT: %s", err);
        return -1;
    }
    slog("config OK: device %s, %d settings, CRC verified", cfg("device_id", "?"), nkv);
    build_args();

    for (int i = 0; i < NCHILD; i++) { ch[i].restarts = 0; ch[i].rapid = 0; ch[i].last_restart = 0; }
    if (spawn_child(C_ALARM) != 0) { set_state(ST_FAULT); snprintf(msg, len, "FAULT: alarm engine did not start"); return -1; }
    int up = 0;
    for (int k = 0; k < 40 && !up; k++) {
        int c = name_open(VG_SERVICE_NAME, 0);
        if (c != -1) { name_close(c); up = 1; } else usleep(50000);
    }
    if (!up) { set_state(ST_FAULT); snprintf(msg, len, "FAULT: alarm engine not answering"); return -1; }
    slog("alarm engine up (pid %d)", (int)ch[C_ALARM].pid);

    for (int i = C_HR; i <= C_BP; i++) {
        spawn_child(i);
        slog("%s started (pid %d), registers [%s]", ch[i].name, (int)ch[i].pid, ch[i].arg[ch[i].argc - 1]);
    }

    set_state(ST_SELFTEST);
    vg_status_reply_t r = { 0 };
    int pass = 0;
    for (int k = 0; k < 30 && !pass; k++) {
        usleep(100000);
        if (query_alarm(&r) == 0 && r.seen_mask == 7u && r.stale_mask == 0u) pass = 1;
    }
    if (!pass) {
        slog("SELF-TEST FAILED: seen mask %X, stale mask %X", r.seen_mask, r.stale_mask);
        set_state(ST_FAULT);
        snprintf(msg, len, "FAULT: self-test failed (sensors reporting: %s%s%s)",
                 (r.seen_mask & 1) ? "HR " : "", (r.seen_mask & 2) ? "SpO2 " : "", (r.seen_mask & 4) ? "BP" : "");
        return -1;
    }
    slog("SELF-TEST PASSED: HR, SpO2 and BP reporting");
    set_state(ST_MONITORING);
    snprintf(msg, len, "ON: monitoring (device %s)", cfg("device_id", "?"));
    return 0;
}

static int power_off(int force, char *msg, size_t len)
{
    if (state == ST_OFF) { snprintf(msg, len, "already off"); return 0; }
    if (!force && state == ST_MONITORING) {
        vg_status_reply_t r;
        if (query_alarm(&r) == 0 && r.alarm_mask != 0) {
            slog("power-off REFUSED: patient alarm active (mask %X)", r.alarm_mask);
            snprintf(msg, len, "REFUSED: a patient alarm is active. Attend to the patient, or use 'vg_ctl off -f'.");
            return -1;
        }
    }
    set_state(ST_SHUTDOWN);
    for (int i = NCHILD - 1; i >= 0; i--) {          /* sensors first, alarm engine last */
        if (ch[i].pid <= 0) continue;
        kill(ch[i].pid, SIGTERM);
        waitpid(ch[i].pid, NULL, 0);
        slog("%s stopped", ch[i].name);
        ch[i].pid = -1;
    }
    if (alarm_coid != -1) { name_close(alarm_coid); alarm_coid = -1; }
    set_state(ST_OFF);
    snprintf(msg, len, "OFF%s", force ? " (forced)" : "");
    return 0;
}

static void status_text(char *msg, size_t len)
{
    vg_status_reply_t r = { 0 };
    int have = (state == ST_MONITORING || state == ST_FAULT) && query_alarm(&r) == 0;
    int n = snprintf(msg, len, "state %s | device %s", state_names[state], cfg("device_id", "?"));
    for (int i = 0; i < NCHILD && n < (int)len; i++)
        n += snprintf(msg + n, len - (size_t)n, " | %s pid %d restarts %d", ch[i].name, (int)ch[i].pid, ch[i].restarts);
    if (have && n < (int)len)
        snprintf(msg + n, len - (size_t)n, " | alarms %X stale %X", r.alarm_mask, r.stale_mask);
}

/* ------------------------------------------------------------- main ---- */

int main(int argc, char *argv[])
{
    int start_off = 0, burn = 0, c;
    while ((c = getopt(argc, argv, "c:ow")) != -1) {
        switch (c) {
        case 'c': snprintf(conf_path, sizeof conf_path, "%s", optarg); break;
        case 'o': start_off = 1; break;
        case 'w': burn = 1; break;
        default:
            fprintf(stderr, "usage: %s [-c config] [-o] | -w [-c config]\n", argv[0]);
            return 1;
        }
    }
    if (burn) return burn_config();

    cps = SYSPAGE_ENTRY(qtime)->cycles_per_sec;
    t0 = ClockCycles();

    struct sched_param sp = { .sched_priority = 55 };   /* above the alarm path: the watchdog must run */
    pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp);

    name_attach_t *att = name_attach(NULL, VG_CTL_NAME, 0);
    if (att == NULL) { perror("vg_supervisor: name_attach (already running?)"); return 1; }
    self_coid = ConnectAttach(0, 0, att->chid, _NTO_SIDE_CHANNEL, 0);

    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_sigchld;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGCHLD, &sa, NULL);

    slog("VitalGuard supervisor started, config %s", conf_path);
    char msg[480];
    if (!start_off) { power_on(msg, sizeof msg); slog("%s", msg); }
    else slog("waiting in OFF; use 'vg_ctl on'");

    for (;;) {
        union { uint16_t type; struct _pulse pulse; vg_ctl_msg_t ctl; } m;
        struct _msg_info info;
        rcvid_t rcvid = MsgReceive(att->chid, &m, sizeof m, &info);
        if (rcvid == -1) {
            if (errno == EINTR) continue;
            perror("vg_supervisor: MsgReceive");
            break;
        }
        if (rcvid == 0) {
            if (m.pulse.code == PULSE_CHILD) reap();
            else if (m.pulse.code == _PULSE_CODE_DISCONNECT) ConnectDetach(m.pulse.scoid);
            continue;
        }
        if (m.type == _IO_CONNECT) { MsgReply(rcvid, EOK, NULL, 0); continue; }
        if (m.type != VG_MSG_CTL || info.msglen < (ssize_t)sizeof(vg_ctl_msg_t)) { MsgError(rcvid, ENOSYS); continue; }

        vg_ctl_reply_t r;
        memset(&r, 0, sizeof r);
        switch (m.ctl.cmd) {
        case VG_CMD_ON:  r.status = power_on(r.text, sizeof r.text); break;
        case VG_CMD_OFF: r.status = power_off((m.ctl.flags & VG_CTL_FORCE) != 0, r.text, sizeof r.text); break;
        default:         status_text(r.text, sizeof r.text); break;
        }
        r.state = (uint32_t)state;
        if (m.ctl.cmd != VG_CMD_STATUS) slog("command %s -> %s", m.ctl.cmd == VG_CMD_ON ? "ON" : "OFF", r.text);
        MsgReply(rcvid, EOK, &r, sizeof r);
    }
    return 0;
}
