/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The low-battery beep of the goggles. Starting a process can block, so only the HUD
 * reader thread calls this, never the display thread. */
#ifndef N3_BUZZER_H
#define N3_BUZZER_H
#include <errno.h>
#include <spawn.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/types.h>
#include <sys/wait.h>

typedef struct { pid_t pid; int error; uint64_t last; } buzzer_state;

/* interval: time between beeps, 0 for none (batt_alarm_interval_us). */
static void buzzer_step(buzzer_state *b, uint64_t interval, uint64_t now)
{
    if (b->pid > 0) {
        int status;
        const pid_t result = waitpid(b->pid, &status, WNOHANG);
        if (result == b->pid || (result < 0 && errno == ECHILD)) b->pid = 0;
    }
    if (!interval || b->pid || (b->last && now - b->last < interval)) return;
    extern char **environ;
    char *args[] = { "/system/bin/test_buzzer", "-c", "2500", "30", "240", NULL };
    const int err = posix_spawn(&b->pid, args[0], NULL, NULL, args, environ);
    if (err) {
        b->pid = 0;
        if (!b->error) fprintf(stderr, "Battery buzzer start failed: %s\n", strerror(err));
    }
    b->error = err;
    b->last = now;
}
#endif
