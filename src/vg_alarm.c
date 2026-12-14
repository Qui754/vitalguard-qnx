/*
 * vg_alarm - VitalGuard alarm engine
 *
 * A QNX message-passing server. Sensors MsgSend() readings to it; it checks
 * thresholds, measures end-to-end latency (sensor wake lateness + IPC time),
 * and replies at once. A periodic timer pulse (every 100 ms) drives stale-
 * sensor detection and a statistics report every 2 s.
 *
 * Latency is split into two parts so it is clear where time goes:
 *   wake = how late the sensor woke vs. its schedule (scheduler + timer tick)
 *   ipc  = MsgSend -> MsgReceive time (QNX message passing)
 *   e2e  = wake + ipc  (sample due -> alarm engine has it)
 *
 * Usage: vg_alarm [-P priority] [-d deadline_us] [-H hr_high] [-h hr_low]
 *                 [-O spo2_low] [-B bp_high] [-b bp_low] [-n debounce]
 *   -n  an alarm starts (and clears) only after n consecutive samples, so a
 *       single motion spike cannot raise a false alarm (default 3)
 *
 * SPDX-License-Identifier: MIT
 */
#include <errno.h>
#include <stdarg.h>
#include <pthread.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/dispatch.h>
#include <sys/neutrino.h>
#include <sys/syspage.h>
#include "vg_common.h"

static const char *const names[VG_NSENSORS] = { "HR", "SpO2", "BP" };
static const char *const units[VG_NSENSORS] = { "bpm", "%", "mmHg" };

typedef struct {
    int      seen;
    int      alarm;
    int      stale;
    pid_t    owner;            /* process currently serving this sensor type (0 = free) */
    int      scoid;            /* its server connection id, to spot its disconnect */
    uint32_t lead_us;          /* sensor's adaptive timer lead (-A)          */
    int      oor_n, ok_n;      /* consecutive out-of-range / in-range samples */
    uint32_t period_us;
    uint64_t last_rx;          /* ClockCycles() of last reading */
    int32_t  last_value;
    int      tech;             /* technical alarm: CHECK SENSOR (v0.9) */
    uint64_t same_since;       /* ClockCycles() when the value last changed */
    /* interval stats (reset every report) */
    uint32_t n;
    uint64_t wake_sum_us, ipc_sum_us, e2e_sum_us;
    uint32_t wake_max_us, ipc_max_us, e2e_max_us;
    uint32_t misses;
    /* totals */
    uint64_t total_n;
    uint32_t worst_e2e_us;
    uint32_t total_misses;
    uint32_t total_alarms;
    uint32_t total_tech;
} sensor_state_t;

typedef union {
    uint16_t       type;
    struct _pulse  pulse;
    vg_vital_msg_t vital;
} recv_buf_t;

static sensor_state_t st[VG_NSENSORS];
static uint64_t cps;            /* ClockCycles per second */
static uint64_t t0;             /* start time in cycles   */
static uint32_t deadline_us = 1000;
static int hr_high = 120, hr_low = 40, spo2_low = 90, bp_high = 180, bp_low = 80, debounce = 3;

/*
 * Non-blocking logging. The alarm path must never wait on slow I/O (a serial
 * console can take milliseconds per line). vlog() only formats into a ring
 * buffer; a low-priority logger thread does the actual writing.
 */
#define LOG_SLOTS 256
#define LOG_LEN   192
static char            logbuf[LOG_SLOTS][LOG_LEN];
static unsigned        log_head, log_tail, log_dropped;
static pthread_mutex_t log_mx = PTHREAD_MUTEX_INITIALIZER;   /* QNX mutexes use priority inheritance */
static pthread_cond_t  log_cv = PTHREAD_COND_INITIALIZER;

static void vlog(const char *fmt, ...)
{
    pthread_mutex_lock(&log_mx);
    if (log_head - log_tail >= LOG_SLOTS) {
        log_dropped++;                                 /* never block the caller */
    } else {
        va_list ap;
        va_start(ap, fmt);
        vsnprintf(logbuf[log_head % LOG_SLOTS], LOG_LEN, fmt, ap);
        va_end(ap);
        log_head++;
        pthread_cond_signal(&log_cv);
    }
    pthread_mutex_unlock(&log_mx);
}

static void *log_thread(void *arg)
{
    (void)arg;
    char line[LOG_LEN];
    unsigned reported_drops = 0;
    for (;;) {
        pthread_mutex_lock(&log_mx);
        while (log_tail == log_head) pthread_cond_wait(&log_cv, &log_mx);
        memcpy(line, logbuf[log_tail % LOG_SLOTS], LOG_LEN);
        log_tail++;
        unsigned drops = log_dropped;
        pthread_mutex_unlock(&log_mx);

        fputs(line, stdout);
        if (drops != reported_drops) {
            printf("(logger: %u lines dropped so far)\n", drops);
            reported_drops = drops;
        }
        fflush(stdout);
    }
    return NULL;
}

static void start_logger(int prio)
{
    pthread_attr_t attr;
    struct sched_param sp = { .sched_priority = prio };
    pthread_t tid;
    pthread_attr_init(&attr);
    pthread_attr_setinheritsched(&attr, PTHREAD_EXPLICIT_SCHED);
    pthread_attr_setschedpolicy(&attr, SCHED_FIFO);
    pthread_attr_setschedparam(&attr, &sp);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    int err = pthread_create(&tid, &attr, log_thread, NULL);
    if (err != 0) fprintf(stderr, "vg_alarm: logger thread: %s\n", strerror(err));
}

static double secs_since_start(uint64_t now) { return (double)(now - t0) / (double)cps; }

static uint32_t cycles_to_us(uint64_t c) { return (uint32_t)((c * 1000000ULL) / cps); }

static void set_priority(int prio)
{
    struct sched_param p = { .sched_priority = prio };
    int err = pthread_setschedparam(pthread_self(), SCHED_FIFO, &p);
    if (err != 0) {
        fprintf(stderr, "vg_alarm: cannot set priority %d: %s\n", prio, strerror(err));
    }
}

static int out_of_range(int s, int32_t v)
{
    switch (s) {
    case VG_HR:   return v > hr_high || v < hr_low;
    case VG_SPO2: return v < spo2_low;
    case VG_BP:   return v > bp_high || v < bp_low;
    default:      return 0;
    }
}

static int multi_alarm;

/* Physically possible ranges; outside them the sensor, not the patient, is wrong. */
static int plausible(int sensor, int32_t v)
{
    switch (sensor) {
    case VG_HR:   return v >= 20 && v <= 250;
    case VG_SPO2: return v >= 50 && v <= 100;
    case VG_BP:   return v >= 40 && v <= 260;
    }
    return 1;
}

static void on_vital(const vg_vital_msg_t *m, uint64_t now, vg_reply_t *reply)
{
    sensor_state_t *s = &st[m->sensor];
    uint32_t ipc_us = (now > m->t_sent) ? cycles_to_us(now - m->t_sent) : 0;
    uint32_t e2e_us = m->wake_late_us + ipc_us;

    if (s->stale) {
        vlog("[%7.2fs] +++ %s sensor back online\n", secs_since_start(now), names[m->sensor]);
    }
    s->seen = 1;
    s->stale = 0;
    s->period_us = m->period_us;
    s->last_rx = now;
    if (m->value != s->last_value || s->same_since == 0) s->same_since = now;
    s->last_value = m->value;
    s->lead_us = m->lead_us;

    s->n++;
    s->total_n++;
    s->wake_sum_us += m->wake_late_us;
    s->ipc_sum_us  += ipc_us;
    s->e2e_sum_us  += e2e_us;
    if (m->wake_late_us > s->wake_max_us) s->wake_max_us = m->wake_late_us;
    if (ipc_us > s->ipc_max_us)           s->ipc_max_us = ipc_us;
    if (e2e_us > s->e2e_max_us)           s->e2e_max_us = e2e_us;
    if (e2e_us > s->worst_e2e_us) s->worst_e2e_us = e2e_us;
    if (e2e_us > deadline_us) {
        s->misses++;
        s->total_misses++;
    }

    /* v0.9: signal-quality checks first. A bad signal raises a technical alarm
     * (CHECK SENSOR) and is NOT judged against patient limits. */
    const char *why = NULL;
    if (m->flags & VG_FLAG_LEADOFF)            why = "lead off / poor contact";
    else if (!plausible(m->sensor, m->value))  why = "implausible value";
    else if (cycles_to_us(now - s->same_since) > 5000000u) why = "value frozen for 5 s";
    if (why && !s->tech) {
        s->total_tech++;
        vlog("[%7.2fs] !!! CHECK SENSOR  %-4s: %s (value %d) - patient limits not checked\n",
             secs_since_start(now), names[m->sensor], why, m->value);
    } else if (!why && s->tech) {
        vlog("[%7.2fs] +++ %s signal OK again\n", secs_since_start(now), names[m->sensor]);
    }
    s->tech = why != NULL;
    if (why) {
        s->oor_n = s->ok_n = 0;
        reply->status = 0;
        reply->alarm_active = (uint32_t)s->alarm;
        return;
    }

    if (out_of_range(m->sensor, m->value)) { s->oor_n++; s->ok_n = 0; }
    else                                   { s->ok_n++;  s->oor_n = 0; }
    int alarm = s->alarm;
    if (!s->alarm && s->oor_n >= debounce) alarm = 1;   /* confirmed by n samples */
    else if (s->alarm && s->ok_n >= debounce) alarm = 0;
    if (alarm && !s->alarm) {
        s->total_alarms++;
        vlog("[%7.2fs] *** ALARM  %-4s = %4d %-4s  (confirmed by %d samples, %u us after the last)\n",
               secs_since_start(now), names[m->sensor], m->value, units[m->sensor], debounce, e2e_us);
    } else if (!alarm && s->alarm) {
        vlog("[%7.2fs] --- clear  %-4s = %4d %s\n",
               secs_since_start(now), names[m->sensor], m->value, units[m->sensor]);
    }
    s->alarm = alarm;

    /* v0.9: several vitals in alarm at once = high-priority combined alarm */
    int nal = 0; char which[32] = "";
    for (int i = 0; i < VG_NSENSORS; i++) if (st[i].alarm) { nal++; strcat(which, " "); strcat(which, names[i]); }
    if (nal >= 2 && !multi_alarm)
        vlog("[%7.2fs] *** HIGH PRIORITY: %d vital signs in alarm at once (%s ) - call for help\n",
             secs_since_start(now), nal, which);
    else if (nal < 2 && multi_alarm)
        vlog("[%7.2fs] --- high-priority alarm cleared\n", secs_since_start(now));
    multi_alarm = nal >= 2;

    reply->status = 0;
    reply->alarm_active = (uint32_t)alarm;
}

static void on_tick(uint32_t tick)
{
    uint64_t now = ClockCycles();

    for (int i = 0; i < VG_NSENSORS; i++) {
        sensor_state_t *s = &st[i];
        if (!s->seen || s->stale) continue;
        uint32_t silent_us = cycles_to_us(now - s->last_rx);
        if (silent_us > 3u * s->period_us + 50000u) {   /* 3 periods + 50 ms grace */
            s->stale = 1;
            vlog("[%7.2fs] !!! SENSOR TIMEOUT  %s silent for %u ms\n",
                   secs_since_start(now), names[i], silent_us / 1000);
        }
    }

    if (tick % 20 != 0) return;   /* report every 2 s */

    int any = 0;
    for (int i = 0; i < VG_NSENSORS; i++) any |= st[i].seen;
    if (!any) return;             /* nothing connected yet: stay quiet */

    vlog("[%7.2fs] ---- report (deadline %u us) ----\n", secs_since_start(now), deadline_us);
    for (int i = 0; i < VG_NSENSORS; i++) {
        sensor_state_t *s = &st[i];
        if (!s->seen) continue;
        uint32_t n = s->n ? s->n : 1;
        vlog("  %-4s %5s %4d %-4s n=%3u  wake %4u/%5u  ipc %3u/%4u  e2e max %5u us  miss %u (tot %u)  alarms %u  lead %u\n",
               names[i], s->stale ? "STALE" : s->tech ? "CHECK" : (s->alarm ? "ALARM" : "ok"),
               s->last_value, units[i], s->n,
               (uint32_t)(s->wake_sum_us / n), s->wake_max_us,
               (uint32_t)(s->ipc_sum_us / n), s->ipc_max_us,
               s->e2e_max_us, s->misses, s->total_misses, s->total_alarms, s->lead_us);
        s->n = 0;
        s->wake_sum_us = s->ipc_sum_us = s->e2e_sum_us = 0;
        s->wake_max_us = s->ipc_max_us = s->e2e_max_us = 0;
        s->misses = 0;
    }
}

int main(int argc, char *argv[])
{
    int prio = 50, c;

    while ((c = getopt(argc, argv, "P:d:H:h:O:B:b:n:")) != -1) {
        switch (c) {
        case 'P': prio = atoi(optarg); break;
        case 'd': deadline_us = (uint32_t)atoi(optarg); break;
        case 'H': hr_high = atoi(optarg); break;
        case 'h': hr_low = atoi(optarg); break;
        case 'O': spo2_low = atoi(optarg); break;
        case 'B': bp_high = atoi(optarg); break;
        case 'b': bp_low = atoi(optarg); break;
        case 'n': debounce = atoi(optarg) > 0 ? atoi(optarg) : 1; break;
        default:
            fprintf(stderr, "usage: %s [-P prio] [-d deadline_us] [-H hr_high] [-h hr_low] [-O spo2_low] [-B bp_high] [-b bp_low] [-n debounce]\n", argv[0]);
            return 1;
        }
    }

    /* QNX 8 is tickless; the clock period only aligns normal-resolution timers. */
    struct _clockperiod cp;
    if (ClockPeriod(CLOCK_REALTIME, NULL, &cp, 0) == 0) {
        printf("vg_alarm: clock period %u us (normal timers align to it)\n", cp.nsec / 1000u);
    }

    set_priority(prio);
    cps = SYSPAGE_ENTRY(qtime)->cycles_per_sec;
    t0 = ClockCycles();

    name_attach_t *att = name_attach(NULL, VG_SERVICE_NAME, 0);
    if (att == NULL) {
        perror("vg_alarm: name_attach");
        return 1;
    }

    /* Periodic 100 ms timer delivered as a pulse to our own channel. */
    int self = ConnectAttach(0, 0, att->chid, _NTO_SIDE_CHANNEL, 0);
    if (self == -1) {
        perror("vg_alarm: ConnectAttach");
        return 1;
    }
    struct sigevent ev;
    SIGEV_PULSE_INIT(&ev, self, prio, VG_PULSE_TICK, 0);
    timer_t tid;
    if (timer_create(CLOCK_MONOTONIC, &ev, &tid) == -1) {
        perror("vg_alarm: timer_create");
        return 1;
    }
    struct itimerspec its = {
        .it_value    = { 0, 100000000 },
        .it_interval = { 0, 100000000 },
    };
    timer_settime(tid, 0, &its, NULL);

    start_logger(10);   /* below the shell/sshd, far below the alarm path */
    printf("vg_alarm: listening as '%s', priority %d (FIFO), deadline %u us, %llu cycles/s\n",
           VG_SERVICE_NAME, prio, deadline_us, (unsigned long long)cps);
    printf("vg_alarm: limits HR %d-%d bpm, SpO2 >= %d %%, BP %d-%d mmHg, debounce %d samples\n",
           hr_low, hr_high, spo2_low, bp_low, bp_high, debounce);
    fflush(stdout);

    uint32_t tick = 0;
    for (;;) {
        recv_buf_t m;
        struct _msg_info info;
        rcvid_t rcvid = MsgReceive(att->chid, &m, sizeof m, &info);
        uint64_t now = ClockCycles();

        if (rcvid == -1) {
            if (errno == EINTR) continue;
            perror("vg_alarm: MsgReceive");
            break;
        }

        if (rcvid == 0) {                      /* pulse */
            switch (m.pulse.code) {
            case VG_PULSE_TICK:
                on_tick(++tick);
                break;
            case _PULSE_CODE_DISCONNECT:       /* a client went away (exit, crash, kill) */
                for (int i = 0; i < VG_NSENSORS; i++) {
                    if (st[i].owner != 0 && st[i].scoid == m.pulse.scoid) {
                        /* free the slot at once, so a restarted sensor is accepted immediately */
                        vlog("[%7.2fs] --- %s sensor disconnected (pid %d), slot freed\n",
                             secs_since_start(ClockCycles()), names[i], (int)st[i].owner);
                        st[i].owner = 0;
                    }
                }
                ConnectDetach(m.pulse.scoid);
                break;
            default:
                break;
            }
            continue;
        }

        if (m.type == _IO_CONNECT) {           /* sent by name_open() */
            MsgReply(rcvid, EOK, NULL, 0);
            continue;
        }
        if (m.type == VG_MSG_STATUS) {         /* asked by the supervisor */
            vg_status_reply_t r = { 0, 0, 0, 0 };
            for (int i = 0; i < VG_NSENSORS; i++) {
                if (st[i].seen)  r.seen_mask  |= 1u << i;
                if (st[i].stale) r.stale_mask |= 1u << i;
                if (st[i].alarm) r.alarm_mask |= 1u << i;
            }
            MsgReply(rcvid, EOK, &r, sizeof r);
            continue;
        }
        if (m.type > _IO_BASE && m.type <= _IO_MAX) {
            MsgError(rcvid, ENOSYS);
            continue;
        }
        if (m.type != VG_MSG_VITAL || info.msglen < (ssize_t)sizeof(vg_vital_msg_t)
            || m.vital.sensor >= VG_NSENSORS) {
            MsgError(rcvid, EINVAL);
            continue;
        }

        /* One live sensor per type: a second one would interleave readings. */
        sensor_state_t *slot = &st[m.vital.sensor];
        if (slot->owner != 0 && !slot->stale && slot->owner != info.pid) {
            MsgError(rcvid, EBUSY);
            continue;
        }
        if (slot->owner != info.pid) {
            if (slot->seen) {
                vlog("[%7.2fs] +++ %s sensor taken over by pid %d\n",
                     secs_since_start(now), names[m.vital.sensor], (int)info.pid);
            }
            slot->owner = info.pid;
        }
        slot->scoid = info.scoid;

        vg_reply_t reply;
        on_vital(&m.vital, now, &reply);
        MsgReply(rcvid, EOK, &reply, sizeof reply);
    }

    name_detach(att, 0);
    return 0;
}
