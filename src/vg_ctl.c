/*
 * vg_ctl - VitalGuard power button / status (talks to vg_supervisor)
 *
 * Usage: vg_ctl on | off [-f] | status
 *   off is refused while a patient alarm is active; -f forces it.
 *
 * SPDX-License-Identifier: MIT
 */
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/dispatch.h>
#include <sys/neutrino.h>
#include "vg_common.h"

int main(int argc, char *argv[])
{
    vg_ctl_msg_t m = { .type = VG_MSG_CTL, .cmd = VG_CMD_STATUS, .flags = 0 };
    if (argc >= 2 && strcmp(argv[1], "on") == 0)          m.cmd = VG_CMD_ON;
    else if (argc >= 2 && strcmp(argv[1], "off") == 0)    m.cmd = VG_CMD_OFF;
    else if (argc >= 2 && strcmp(argv[1], "status") == 0) m.cmd = VG_CMD_STATUS;
    else { fprintf(stderr, "usage: %s on | off [-f] | status\n", argv[0]); return 1; }
    if (argc >= 3 && strcmp(argv[2], "-f") == 0) m.flags |= VG_CTL_FORCE;

    int coid = name_open(VG_CTL_NAME, 0);
    if (coid == -1) { printf("VitalGuard supervisor is not running\n"); return 2; }

    vg_ctl_reply_t r;
    memset(&r, 0, sizeof r);
    if (MsgSend(coid, &m, sizeof m, &r, sizeof r) == -1) {
        fprintf(stderr, "vg_ctl: %s\n", strerror(errno));
        return 2;
    }
    r.text[sizeof r.text - 1] = '\0';
    printf("%s\n", r.text);
    name_close(coid);
    return r.status == 0 ? 0 : 1;
}
