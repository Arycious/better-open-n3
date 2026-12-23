/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The LCD watcher of n3_lcd_phase.h (n3_lcd_control) against a simulated display, camera and renderer: when it changes
 * the timing, and that every way out gives 60 Hz back. Linux only. Built and run by tests/test_analog_native.py. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <fcntl.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>
#include <dirent.h>
#include <sched.h>
#include <sys/ioctl.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <sys/wait.h>

/* Always evaluated (side effects inside), also under -DNDEBUG. */
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #c); exit(1); } } while (0)

static uint64_t sim_now;
static uint64_t now_us(void) { return sim_now; }
static int sim_usleep(useconds_t us);
static int sim_ioctl(int fd, unsigned long what, void *arg);
static pid_t sim_getppid(void);
/* A /proc of our own, and what the watcher asks of the threads in it. */
static char proc_root[64];
static struct { pid_t tid; int policy, priority; } asked[32];
static unsigned n_asked;
static const char *sim_path(const char *path)
{
    static char p[320];
    snprintf(p, sizeof p, "%s%s", proc_root, path);
    return p;
}
static int sim_open(const char *path, int flags) { return strncmp(path, "/proc/", 6) ? 1000 : open(sim_path(path), flags); }
static int sim_close(int fd) { return fd == 1000 ? 0 : close(fd); }
static DIR *sim_opendir(const char *path) { return *proc_root ? opendir(sim_path(path)) : NULL; }
static int sim_sched(pid_t tid, int policy, const struct sched_param *param)
{
    if (tid && n_asked < 32) {
        asked[n_asked].tid = tid;
        asked[n_asked].policy = policy;
        asked[n_asked++].priority = param->sched_priority;
    }
    return 0;
}
static void (*sim_signal(int sig, void (*handler)(int)))(int) { (void)sig; return handler; }
#define usleep sim_usleep
#define ioctl sim_ioctl
#define getppid sim_getppid
#define open sim_open
#define close sim_close
#define opendir sim_opendir
#define signal sim_signal
#define sched_setscheduler sim_sched
#include "n3_lcd_phase.h"
#undef usleep
#undef ioctl
#undef getppid
#undef open
#undef close
#undef opendir
#undef signal
#undef sched_setscheduler

#define S 1000000ull
#define OWNER 77
/* mode: 0 Off, 1 Standard, 2 Ultra. field: a stable NTSC field of the live picture. */
typedef struct { int mode, field; double phase; int channel; } sim_input;
static struct {
    n3_lcd_shared shm;
    uint32_t timing[13];
    double vsync, field, last_vsync; /* the next of each, us */
    unsigned changes;
    uint64_t end, dead_at;        /* the renderer asks the watcher to stop, or is killed */
    uint64_t out_of_range;        /* time with the LCD locked at a phase outside the range */
    int last_channel;
    sim_input (*input)(uint64_t at);
} sim;

static double sim_period(void) { return (double)sim.timing[4] * sim.timing[9] / 148.5; }
static const double sim_field_us = 1001000.0 / 60.0;

static void sim_run(uint64_t until)
{
    while (sim_now < until) {
        double next = sim.vsync < sim.field ? sim.vsync : sim.field;
        if (next > (double)until) { sim_now = until; break; }
        if (next > (double)sim_now) sim_now = (uint64_t)next;
        const int alive = !sim.dead_at || sim_now < sim.dead_at;
        if (sim.vsync <= sim.field) {
            if (alive) n3_lcd_vsync(NULL, NULL, NULL);
            sim.last_vsync = sim.vsync;
            sim.vsync += sim_period();
        } else {
            const sim_input in = sim.input(sim_now);
            if (alive) {
                if (sim_now >= sim.end) __atomic_store_n(&sim.shm.stop, 1, __ATOMIC_RELEASE);
                n3_lcd_want_beam(in.mode == 2, 0);
                if (!in.mode) n3_lcd_enable(0);
                if (in.channel != sim.last_channel) {
                    sim.last_channel = in.channel;
                    n3_lcd_retuned();
                }
                const uint64_t push = sim_now + (uint64_t)in.phase;
                if (in.mode && in.field && !n3_lcd_quiet()) {
                    n3_lcd_enable(1);
                    /* Stamped at once although the push is 3.3 ms on: the watcher looks 600 ms back, and skips what is ahead. */
                    n3_lcd_submitted(push + 3300, push);
                    if (sim.shm.owned && sim.timing[4] != 2200) {
                        const double wait = fmod(sim.vsync - (double)push - (in.mode == 2 ? 0 : 3300) + 10 * sim_period(), sim_period());
                        if (in.mode == 2 ? wait < N3_LCD_BEAM_MIN || wait > N3_LCD_BEAM_MAX : wait < N3_LCD_PHASE_MIN || wait > N3_LCD_PHASE_MAX)
                            sim.out_of_range += (uint64_t)sim_field_us;
                    }
                }
            }
            sim.field += sim_field_us;
        }
    }
}
static int sim_usleep(useconds_t us) { sim_run(sim_now + us); return 0; }
static pid_t sim_getppid(void) { return sim.dead_at && sim_now >= sim.dead_at ? 1 : OWNER; }
static int sim_ioctl(int fd, unsigned long what, void *arg)
{
    n3_lcd_req *r = arg;
    (void)fd;
    if (what == 0xc4204424UL) { memcpy(r->timing, sim.timing, sizeof sim.timing); return 0; }
    CHECK(what == 0xc4204423UL);
    memcpy(sim.timing, r->timing, sizeof sim.timing);
    sim.changes++;
    sim.vsync = sim.last_vsync + 23870;    /* the measured gap, which takes 9.5 ms off the phase */
    return 0;
}
static int sim_stock(void)
{
    n3_lcd_req stock, tuned;
    n3_lcd_timings(&stock, &tuned);
    return !memcmp(sim.timing, stock.timing, sizeof sim.timing);
}
/* One session of the watcher from its start to its end; the LCD must be at 60 Hz then. */
static void session(sim_input (*input)(uint64_t), uint64_t seconds, uint64_t dead_at)
{
    n3_lcd_req stock, tuned;
    n3_lcd_timings(&stock, &tuned);
    memset(&sim, 0, sizeof sim);
    memcpy(sim.timing, stock.timing, sizeof sim.timing);
    sim_now = 100 * S;
    sim.vsync = sim.field = (double)sim_now;
    sim.end = sim_now + seconds * S;
    sim.dead_at = dead_at;
    sim.input = input;
    n3_lcd = &sim.shm;
    n3_lcd_control(OWNER);
    CHECK(sim_stock() && !sim.shm.owned);
}
static uint64_t t_s(uint64_t at) { return (at - 100 * S) / S; }

static sim_input steady(uint64_t at) { (void)at; return (sim_input){ 1, 1, 0, 0 }; }
static sim_input steady_ultra(uint64_t at) { (void)at; return (sim_input){ 2, 1, 0, 0 }; }
static sim_input off(uint64_t at) { (void)at; return (sim_input){ 0, 1, 0, 0 }; }
static sim_input short_losses(uint64_t at) { return (sim_input){ 1, t_s(at) < 30 || t_s(at) % 10 > 1, 0, 0 }; }
/* A weak signal: no picture for 8 of every 12 s. Then a battery change: 20 s without a picture, and the camera is back
 * at another phase. Then the transmitter is gone. */
static sim_input weak(uint64_t at) { return (sim_input){ 1, t_s(at) < 30 || t_s(at) % 12 > 7, 0, 0 }; }
static sim_input battery_change(uint64_t at)
{
    return (sim_input){ 1, t_s(at) < 40 || t_s(at) >= 60, t_s(at) >= 60 ? 8000 : 0, 0 };
}
static sim_input gone(uint64_t at)
{
    if (t_s(at) == 80) CHECK(!sim_stock());    /* 40 s without a picture */
    if (t_s(at) >= 87) CHECK(sim_stock());
    return (sim_input){ 1, t_s(at) < 40, 0, 0 };
}
static sim_input pal_after_60(uint64_t at) { return (sim_input){ 1, t_s(at) < 60, 0, 0 }; }
/* Another drone after 40 s: the picture is gone for a second and the new camera's fields end 8 ms later. */
static sim_input other_channel(uint64_t at)
{
    const int b = t_s(at) >= 40;
    return (sim_input){ 1, t_s(at) != 40, b ? 8000 : 0, b };
}
static sim_input other_channel_ultra(uint64_t at)
{
    sim_input in = other_channel(at);
    in.mode = 2;
    return in;
}

/* Off, Standard and Ultra in any order, each for 0.3 to 25 s. Once Off for 1.5 s the LCD is at 60 Hz. */
static uint64_t mode_until, off_since;
static int mode_now;
static sim_input any_order(uint64_t at)
{
    if (at >= mode_until) {
        mode_until = at + 300000 + (uint64_t)(rand() % 2 ? rand() % 2000 : rand() % 25000) * 1000;
        mode_now = rand() % 3;
        off_since = at;
    }
    if (!mode_now && at - off_since > 1500000) CHECK(sim_stock());
    return (sim_input){ mode_now, 1, 0, 0 };
}

static void put_stat(const char *dir, int tid, const char *comm, int priority, int policy)
{
    char path[200];
    snprintf(path, sizeof path, "%s/%d", dir, tid);
    CHECK(!mkdir(path, 0700));
    strcat(path, "/stat");
    FILE *f = fopen(path, "w");
    CHECK(f != NULL);
    fprintf(f, "%d (%s) S", tid, comm);
    for (int field = 4; field < 40; field++) fprintf(f, " %d", field);
    fprintf(f, " %d %d 0 0 0\n", priority, policy);
    CHECK(!fclose(f));
}
static int was_asked(pid_t tid, int policy, int priority)
{
    for (unsigned i = 0; i < n_asked; i++)
        if (asked[i].tid == tid && (asked[i].policy & 0xff) == policy && asked[i].priority == priority) return 1;
    return 0;
}

/* During a change the driver's threads go above the receiver's decoder, and the decoder leaves the real-time class.
 * Opened from the goggles' own menu the receiver is /vendor/odji_s2_sdr_daemon, and the kernel keeps 15 letters. */
static void test_priorities(const char *receiver)
{
    char dir[200], cmd[100];
    strcpy(proc_root, "/tmp/n3_lcd_XXXXXX");
    CHECK(mkdtemp(proc_root) != NULL);
    snprintf(dir, sizeof dir, "%s/proc", proc_root);
    CHECK(!mkdir(dir, 0700));
    put_stat(dir, 40, "vop0_rt_work_th", 1, SCHED_RR);
    put_stat(dir, 41, "vop0_dly_work_t", 1, SCHED_RR);
    put_stat(dir, 50, "another_daemon", 30, SCHED_FIFO);
    for (int in_task = 0; in_task < 2; in_task++) {    /* the kernel opens /proc/<thread> as well, without listing it */
        put_stat(dir, 60, receiver, 0, SCHED_OTHER);
        put_stat(dir, 61, receiver, 30, SCHED_FIFO);
        put_stat(dir, 62, receiver, 38, SCHED_FIFO);
        put_stat(dir, 63, receiver, 45, SCHED_FIFO);   /* the USB reader */
        snprintf(dir, sizeof dir, "%s/proc/60/task", proc_root);
        CHECK(in_task || !mkdir(dir, 0700));
    }
    n_asked = 0;
    n3_lcd_find_driver();
    session(steady, 20, 0);
    CHECK(sim.changes == 2);
    for (int tid = 40; tid <= 41; tid++) CHECK(was_asked(tid, SCHED_FIFO, N3_LCD_DRIVER_FIFO) && was_asked(tid, SCHED_RR, 1));
    CHECK(was_asked(61, SCHED_OTHER, 0) && was_asked(62, SCHED_OTHER, 0));
    CHECK(!was_asked(60, SCHED_OTHER, 0) && !was_asked(63, SCHED_OTHER, 0) && !was_asked(50, SCHED_OTHER, 0));
    snprintf(cmd, sizeof cmd, "rm -r %s", proc_root);
    CHECK(!system(cmd));
    *proc_root = 0;
    memset(n3_lcd_driver, 0, sizeof n3_lcd_driver);
}

int main(int argc, char **argv)
{
    const int only = argc > 1 ? atoi(argv[1]) : 0;   /* one part on its own */
    if (!only || only == 1) {
        session(off, 60, 0);
        CHECK(sim.changes == 0);
        session(steady, 300, 0);
        CHECK(sim.changes == 2 && !sim.out_of_range);
        session(steady_ultra, 300, 0);
        CHECK(sim.changes == 2 && !sim.out_of_range);
        session(short_losses, 300, 0);
        CHECK(sim.changes == 2);
        session(weak, 600, 0);
        CHECK(sim.changes == 2);                         /* a signal that comes and goes keeps the timing */
        session(battery_change, 200, 0);
        CHECK(sim.changes == 4 && sim.out_of_range < 10 * S);
        session(gone, 120, 0);
        CHECK(sim.changes == 2);
        session(pal_after_60, 120, 0);
        CHECK(sim.changes == 2);
        srand(1);
        for (int i = 0; i < 40; i++) { mode_until = 0; session(any_order, 300, 0); }
        for (int i = 0; i < 300; i++) session(i & 1 ? steady : steady_ultra, 60, 100 * S + (uint64_t)rand() % (50 * S));
        sim_now = 0;
    }
    if (!only || only == 2) {
        test_priorities("s2_sdr_daemon");
        test_priorities("odji_s2_sdr_dae");
    }
    if (!only || only == 3) {
        /* The lock on the other camera takes some seconds, not the two minutes between recalibrations. */
        session(other_channel, 200, 0);
        CHECK(sim.changes == 4 && sim.out_of_range < 10 * S);
        session(other_channel_ultra, 200, 0);
        CHECK(sim.changes == 4 && sim.out_of_range < 10 * S);
    }
    puts("lcd: ok");
    return 0;
}
