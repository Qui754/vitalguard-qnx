/*
 * VitalGuard - shared definitions
 * Real-time patient-vitals monitor for QNX 8.0
 * SPDX-License-Identifier: MIT
 */
#ifndef VG_COMMON_H
#define VG_COMMON_H

#include <stdint.h>
#include <sys/iomsg.h>
#include <sys/neutrino.h>

/* Name the alarm engine registers with name_attach(); sensors find it with name_open(). */
#define VG_SERVICE_NAME  "vitalguard"

/* Our message type sits above the QNX I/O message range so it can't clash with _IO_* types. */
#define VG_MSG_VITAL     (_IO_MAX + 1)

/* Pulse code for the alarm engine's periodic housekeeping timer. */
#define VG_PULSE_TICK    (_PULSE_CODE_MINAVAIL + 1)

typedef enum {
    VG_HR = 0,     /* heart rate, bpm          */
    VG_SPO2 = 1,   /* oxygen saturation, %     */
    VG_BP = 2,     /* systolic pressure, mmHg  */
    VG_NSENSORS = 3
} vg_sensor_t;

/* Sensor -> alarm engine (sent with MsgSend). */
typedef struct {
    uint16_t type;          /* VG_MSG_VITAL                                  */
    uint16_t sensor;        /* vg_sensor_t                                   */
    uint32_t seq;           /* sample number                                 */
    int32_t  value;         /* reading in the sensor's unit                  */
    uint32_t period_us;     /* sampling period, used for stale detection     */
    uint32_t wake_late_us;  /* how late the sensor woke vs. its schedule     */
    uint32_t lead_us;       /* how early the sensor arms its timer (-A)      */
    uint32_t flags;         /* VG_FLAG_* (v0.9)                              */
    uint64_t t_sent;        /* ClockCycles() just before MsgSend             */
} vg_vital_msg_t;

#define VG_FLAG_LEADOFF  1u   /* electrode/optical contact lost (front-end flag) */

/* Alarm engine -> sensor (MsgReply). */
typedef struct {
    int32_t  status;
    uint32_t alarm_active;
} vg_reply_t;

/* ---- control plane (v0.8) ---- */
#define VG_CTL_NAME      "vitalguard-ctl"  /* supervisor's name */
#define VG_MSG_STATUS    (_IO_MAX + 2)     /* supervisor -> alarm engine */
#define VG_MSG_CTL       (_IO_MAX + 3)     /* vg_ctl -> supervisor       */

enum { VG_CMD_STATUS = 0, VG_CMD_ON = 1, VG_CMD_OFF = 2 };
#define VG_CTL_FORCE 1u

typedef struct { uint16_t type; uint16_t cmd; uint32_t flags; } vg_ctl_msg_t;
typedef struct { int32_t status; uint32_t state; char text[480]; } vg_ctl_reply_t;

typedef struct { uint16_t type; uint16_t zero; } vg_status_msg_t;
typedef struct {
    int32_t  status;
    uint32_t alarm_mask;   /* bit n = sensor n in alarm   */
    uint32_t stale_mask;   /* bit n = sensor n silent     */
    uint32_t seen_mask;    /* bit n = sensor n has reported */
} vg_status_reply_t;

#endif /* VG_COMMON_H */
