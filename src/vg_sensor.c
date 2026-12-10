/*
 * vg_sensor - simulated vital-sign sensor
 *
 * Wakes on a fixed period, measures how late it woke, and sends the reading to
 * the alarm engine with QNX synchronous message passing (MsgSend). Every 20 s
 * it injects a short abnormal episode so the alarm engine has something to catch.
 *
 * Timing (default): a QNX high-resolution timer (timer_create + TIMER_TOLERANCE)
 * that delivers a pulse to a private channel. It is re-armed as a one-shot
 * absolute timer for every sample, so each sample's due time is exact and any
 * hiccup re-aligns to the 10 ms grid (a periodic timer can drift in phase after
 * an overrun). QNX 8 is tickless; normal timers align to the 1 ms clock period,
 * high-resolution timers do not.
 * Timing (-L): plain clock_nanosleep(), for comparison.
 *
 * Usage: vg_sensor -t hr|spo2|bp [-p period_ms] [-P priority] [-n] [-L] [-A] [-c cpu]
 *   -n  no abnormal episodes
 *   -L  use a normal-resolution sleep instead of the high-resolution timer
 *   -A  adaptive timer lead: learn how late the timer fires and arm it that
 *       much earlier (cancels a steady offset, e.g. virtual-timer drift)
 *   -c  pin this sensor to one CPU (ThreadCtl _NTO_TCTL_RUNMASK)
 *   -R  front-end register settings (simulated init; real device: SPI writes)
 *
 * SPDX-License-Identifier: MIT
 */
#include <errno.h>
#include <stdint.h>
#include <math.h>
#include <pthread.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/dispatch.h>
#include <sys/neutrino.h>
#include <sys/procmgr.h>
#include "vg_common.h"

#define VG_PULSE_PERIOD (_PULSE_CODE_MINAVAIL + 2)

static const char *const names[VG_NSENSORS] = { "HR", "SpO2", "BP" };

static void set_priority(int prio)
{
    struct sched_param p = { .sched_priority = prio };
    int err = pthread_setschedparam(pthread_self(), SCHED_FIFO, &p);
    if (err != 0) {
        fprintf(stderr, "vg_sensor: cannot set priority %d: %s\n", prio, strerror(err));
    }
}

static int parse_sensor(const char *s)
{
    if (strcmp(s, "hr") == 0)   return VG_HR;
    if (strcmp(s, "spo2") == 0) return VG_SPO2;
    if (strcmp(s, "bp") == 0)   return VG_BP;
    return -1;
}

/* Simulated physiology. t = seconds since start. */
static int32_t simulate(int sensor, double t, int episodes)
{
    double noise = (rand() % 1000) / 1000.0 - 0.5;   /* -0.5 .. +0.5 */
    double phase = fmod(t, 20.0);

    switch (sensor) {
    case VG_HR:     /* tachycardia episode at 15-17 s of every 20 s */
        if (episodes && phase >= 15.0 && phase < 17.0) return 135 + (int32_t)lround(noise * 4);
        return (int32_t)lround(72.0 + 6.0 * sin(t * 0.5) + noise * 4.0);
    case VG_SPO2:   /* desaturation episode at 5-7 s */
        if (episodes && phase >= 5.0 && phase < 7.0) return 86;
        return (int32_t)lround(97.0 + noise * 2.0);
    case VG_BP:     /* hypertensive episode at 10-12 s */
        if (episodes && phase >= 10.0 && phase < 12.0) return 190 + (int32_t)lround(noise * 6);
        return (int32_t)lround(120.0 + 5.0 * sin(t * 0.3) + noise * 6.0);
    default:
        return 0;
    }
}

static int connect_engine(void)
{
    int coid, said = 0;
    while ((coid = name_open(VG_SERVICE_NAME, 0)) == -1) {
        if (!said) {
            fprintf(stderr, "vg_sensor: waiting for alarm engine...\n");
            said = 1;
        }
        usleep(10000);    /* retry every 10 ms: keep the blind gap short after an engine restart */
    }
    return coid;
}

static int64_t now_ns(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000000000LL + ts.tv_nsec;
}

static struct timespec ns_to_ts(int64_t ns)
{
    struct timespec ts = { .tv_sec = (time_t)(ns / 1000000000LL), .tv_nsec = (long)(ns % 1000000000LL) };
    return ts;
}

static timer_t hires_tid;

/* High-resolution QNX timer -> pulse on a private channel. Returns the channel id, or -1. */
static int start_hires_timer(int prio)
{
    /* High-resolution timers need this ability; root can grant it to itself. */
    procmgr_ability(0, PROCMGR_ADN_ROOT | PROCMGR_AOP_ALLOW | PROCMGR_AID_HIGH_RESOLUTION_TIMER,
                    PROCMGR_AID_EOL);

    int chid = ChannelCreate(0);
    if (chid == -1) { perror("vg_sensor: ChannelCreate"); return -1; }
    int coid = ConnectAttach(0, 0, chid, _NTO_SIDE_CHANNEL, 0);
    if (coid == -1) { perror("vg_sensor: ConnectAttach"); return -1; }

    struct sigevent ev;
    SIGEV_PULSE_INIT(&ev, coid, prio, VG_PULSE_PERIOD, 0);
    if (timer_create(CLOCK_MONOTONIC, &ev, &hires_tid) == -1) { perror("vg_sensor: timer_create"); return -1; }

    /* A tolerance below one clock period makes this a high-resolution timer. */
    struct itimerspec tol = { .it_value = { 0, 1 } };
    if (timer_settime(hires_tid, TIMER_TOLERANCE, &tol, NULL) == -1) {
        perror("vg_sensor: TIMER_TOLERANCE (continuing with a normal timer)");
    }
    return chid;
}

/* Arm the timer once, for an absolute due time. */
static int arm_hires_timer(int64_t due_ns)
{
    struct itimerspec its = { .it_value = ns_to_ts(due_ns), .it_interval = { 0, 0 } };
    return timer_settime(hires_tid, TIMER_ABSTIME, &its, NULL);
}

int main(int argc, char *argv[])
{
    int sensor = VG_HR, period_ms = 10, prio = 40, episodes = 1, lowres = 0, c;
    int adaptive = 0, pin_cpu = -1;
    const char *regs = NULL;

    while ((c = getopt(argc, argv, "t:p:P:nLAc:R:")) != -1) {
        switch (c) {
        case 't': sensor = parse_sensor(optarg); break;
        case 'p': period_ms = atoi(optarg); break;
        case 'P': prio = atoi(optarg); break;
        case 'n': episodes = 0; break;
        case 'L': lowres = 1; break;
        case 'A': adaptive = 1; break;
        case 'c': pin_cpu = atoi(optarg); break;
        case 'R': regs = optarg; break;   /* front-end register settings from the burned config */
        default:
            fprintf(stderr, "usage: %s -t hr|spo2|bp [-p period_ms] [-P prio] [-n] [-L] [-A] [-c cpu]\n", argv[0]);
            return 1;
        }
    }
    if (sensor < 0 || period_ms <= 0) {
        fprintf(stderr, "vg_sensor: bad -t or -p\n");
        return 1;
    }

    set_priority(prio);
    if (pin_cpu >= 0) {
        if (ThreadCtl(_NTO_TCTL_RUNMASK, (void *)(uintptr_t)(1u << pin_cpu)) == -1) {
            perror("vg_sensor: ThreadCtl(_NTO_TCTL_RUNMASK)");
            pin_cpu = -1;
        }
    }
    srand((unsigned)getpid());

    if (regs) printf("vg_sensor %s: front-end initialised, registers [%s]\n", names[sensor], regs);
    int coid = connect_engine();

    const int64_t period_ns = (int64_t)period_ms * 1000000LL;
    const int64_t start_ns = now_ns() + period_ns;
    int chid = -1;
    if (!lowres) {
        chid = start_hires_timer(prio);
        if (chid == -1) lowres = 1;
    }
    char where[24] = "any CPU";
    if (pin_cpu >= 0) snprintf(where, sizeof where, "CPU %d", pin_cpu);
    printf("vg_sensor %s: period %d ms, priority %d (FIFO), %s timer%s, %s, connected\n",
           names[sensor], period_ms, prio, lowres ? "normal (clock_nanosleep)" : "high-resolution",
           adaptive ? " + adaptive lead" : "", where);
    fflush(stdout);

    vg_vital_msg_t msg;
    vg_reply_t reply;
    memset(&msg, 0, sizeof msg);
    msg.type = VG_MSG_VITAL;
    msg.sensor = (uint16_t)sensor;
    msg.period_us = (uint32_t)period_ms * 1000u;

    int64_t due = start_ns;          /* due time of the sample we are about to take */
    int busy_count = 0;
    /* Adaptive lead: arm the timer this much before 'due'. Tracks the timer's
       steady lateness so that we wake about LEAD_TARGET_NS late on average. */
    const int64_t LEAD_TARGET_NS = 20000;
    const int64_t lead_max = period_ns - 1000000;
    int64_t lead = 0, lead_printed = 0;
    for (uint32_t seq = 0;; seq++) {
        int64_t arm_at = due - lead;
        if (lowres) {
            struct timespec ts = ns_to_ts(arm_at);
            while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &ts, NULL) == EINTR) { }
        } else {
            if (arm_hires_timer(arm_at) == -1) { perror("vg_sensor: timer_settime"); return 1; }
            struct _pulse pulse;
            if (MsgReceivePulse(chid, &pulse, sizeof pulse, NULL) == -1) {
                perror("vg_sensor: MsgReceivePulse");
                return 1;
            }
        }

        int64_t woke = now_ns();
        int64_t raw_ns = woke - due;            /* signed: <0 means woke early */
        int64_t late_ns = raw_ns < 0 ? 0 : raw_ns;

        if (adaptive && raw_ns < period_ns) {   /* ignore true starvation */
            lead += (raw_ns - LEAD_TARGET_NS) / 8;
            if (lead < 0) lead = 0;
            if (lead > lead_max) lead = lead_max;
            int64_t d = lead - lead_printed;
            if (d > 1000000 || d < -1000000) {   /* report changes over 1 ms */
                fprintf(stderr, "vg_sensor %s: timer lead now %lld us\n",
                        names[sensor], (long long)(lead / 1000));
                lead_printed = lead;
            }
        }

        /* Next sample: stay on the start_ns + n*period grid; if we fell behind, skip ahead. */
        due += period_ns;
        if (due <= woke) {
            due = start_ns + ((woke - start_ns) / period_ns + 1) * period_ns;
        }

        msg.seq = seq;
        msg.value = simulate(sensor, seq * (period_ms / 1000.0), episodes);
        msg.wake_late_us = (uint32_t)(late_ns / 1000);
        msg.lead_us = (uint32_t)(lead / 1000);
        msg.t_sent = ClockCycles();

        if (MsgSend(coid, &msg, sizeof msg, &reply, sizeof reply) == -1) {
            if (errno == EBUSY) {
                /* Another sensor of this type is live. Give it up to 1 s to go away. */
                if (++busy_count >= 100) {
                    fprintf(stderr, "vg_sensor %s: another %s sensor is already running, exiting\n",
                            names[sensor], names[sensor]);
                    return 2;
                }
                continue;
            }
            fprintf(stderr, "vg_sensor %s: lost alarm engine (%s), reconnecting\n",
                    names[sensor], strerror(errno));
            name_close(coid);
            coid = connect_engine();
        } else {
            busy_count = 0;
        }
    }
    return 0;
}
