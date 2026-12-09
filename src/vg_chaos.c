/*
 * vg_chaos - CPU load generator
 *
 * Starts one busy-spinning thread per CPU at a chosen FIFO priority, standing
 * in for logging, UI and network work on a real device. On QNX, threads at a
 * higher priority are unaffected; threads below it are starved.
 *
 * SAFETY: keep -P below 10 (the shell and sshd run at 10), or always pass -d,
 * otherwise you can lock yourself out of the VM. Default: priority 8, 30 s.
 *
 * Usage: vg_chaos [-n threads] [-P priority] [-d seconds]   (-d 0 = forever)
 *
 * SPDX-License-Identifier: MIT
 */
#include <pthread.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/syspage.h>

static volatile int stop;

static void *spin(void *arg)
{
    (void)arg;
    volatile unsigned long x = 0;
    while (!stop) x++;
    return NULL;
}

int main(int argc, char *argv[])
{
    int n = _syspage_ptr->num_cpu, prio = 8, secs = 30, c;

    while ((c = getopt(argc, argv, "n:P:d:")) != -1) {
        switch (c) {
        case 'n': n = atoi(optarg); break;
        case 'P': prio = atoi(optarg); break;
        case 'd': secs = atoi(optarg); break;
        default:
            fprintf(stderr, "usage: %s [-n threads] [-P prio] [-d seconds]\n", argv[0]);
            return 1;
        }
    }
    if (n < 1) n = 1;
    if (n > 64) n = 64;

    pthread_t th[64];
    pthread_attr_t attr;
    struct sched_param sp = { .sched_priority = prio };
    pthread_attr_init(&attr);
    pthread_attr_setinheritsched(&attr, PTHREAD_EXPLICIT_SCHED);
    pthread_attr_setschedpolicy(&attr, SCHED_FIFO);
    pthread_attr_setschedparam(&attr, &sp);

    printf("vg_chaos: %d spinning threads at priority %d (FIFO) for %s%d s\n",
           n, prio, secs ? "" : "forever, ", secs);
    fflush(stdout);

    for (int i = 0; i < n; i++) {
        int err = pthread_create(&th[i], &attr, spin, NULL);
        if (err != 0) {
            fprintf(stderr, "vg_chaos: pthread_create: %s\n", strerror(err));
            n = i;
            break;
        }
    }

    if (secs > 0) sleep((unsigned)secs);
    else pause();

    stop = 1;
    for (int i = 0; i < n; i++) pthread_join(th[i], NULL);
    printf("vg_chaos: done\n");
    return 0;
}
