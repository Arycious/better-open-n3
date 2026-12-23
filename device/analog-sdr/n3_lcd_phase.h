/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Verified N3 LCD timings. A separate watcher owns the adjustment so it can restore on renderer failure. */
#ifndef N3_LCD_PHASE_H
#define N3_LCD_PHASE_H
#include <math.h>
#include <sched.h>
#include <sys/ioctl.h>
#include <sys/prctl.h>
#include <sys/wait.h>

#define N3_LCD_SAMPLES 64
#define N3_LCD_STOCK_US 16666.667
#define N3_LCD_NTSC_US 16683.333
#define N3_LCD_TAU 6.283185307179586

typedef struct {
    uint32_t header[6], timing[13], reserved[245];
} n3_lcd_req;
_Static_assert(sizeof(n3_lcd_req) == 0x420, "N3 display timing ioctl size");

/* A timing change leaves the LCD 22-28 ms without a VSYNC, and all the blackouts filmed on the
 * N3 were among the longer gaps. The renderer's own work stretches them, so it pauses from the
 * request until the first VSYNC after the gap, which came at most 35 ms after the request. */
#define N3_LCD_QUIET_US 36000u
#define N3_LCD_LONG_US 20000u
/* Each recalibration is two timing changes: a camera far off 59.94 Hz must not cause them all the time. */
#define N3_LCD_RELOCK_US 120000000u
/* Mean time from a push to the next VSYNC. VIDEO0 takes a push for that refresh until about 1.1 ms
 * before it, and 1 % of the pushes come 1 ms later than the mean. */
#define N3_LCD_PHASE_MIN 2000.0
#define N3_LCD_PHASE_MAX 6000.0
#define N3_LCD_TARGET 13200.0 /* the same time before the change to 59.94 Hz, which takes about 9.5 ms off it */
/* Beam (n3_beam.h) counts from the end of the field instead: complete frames are pushed 3.3 ms after it, and Beam
 * sends the upper rows 3.1 ms before it. Below 1 ms the lower rows run out of time in the slowest fields. */
#define N3_LCD_BEAM_MIN 1000.0
#define N3_LCD_BEAM_MAX 7500.0
#define N3_LCD_BEAM_TARGET 12000.0
#define N3_LCD_SETTLE_US 700000u /* n3_lcd_angle looks 600 ms back: only VSYNCs of the new timing */
#define N3_LCD_FINISH_US 40000u  /* longer than Beam needs to finish the field it sent early */
typedef struct {
    uint64_t push[N3_LCD_SAMPLES], vsync[N3_LCD_SAMPLES];
    uint32_t put_index, vs_index;
    uint64_t good, quiet_until, beam_since; /* beam_since: locked at the phase for Beam, 0: not so now */
    int stop, owned; /* owned: the LCD may be off its stock timing */
    int beam;        /* the phase wanted: 1 for Beam */
} n3_lcd_shared;

static n3_lcd_shared *n3_lcd;
static pid_t n3_lcd_watcher;

static void n3_lcd_stamp(uint64_t *samples, uint32_t *index, uint64_t stamp)
{
    unsigned slot = __atomic_fetch_add(index, 1, __ATOMIC_RELAXED) % N3_LCD_SAMPLES;
    __atomic_store_n(&samples[slot], stamp, __ATOMIC_RELEASE);
}

/* The HAL's callback thread starts with the core and priority of the renderer (3, FIFO 20) and waits while that
 * draws: with the menu open every VSYNC was stamped 2.7-5.3 ms late. One step above, for Beam: 0.1 ms at most. */
#define N3_LCD_CALLBACK_FIFO 21
static void n3_lcd_callback_priority(int beam)
{
    static int raised, policy;
    static struct sched_param before;
    if (beam == raised) return;
    const struct sched_param above = { .sched_priority = N3_LCD_CALLBACK_FIFO };
    if (beam) {
        policy = sched_getscheduler(0);
        (void)sched_getparam(0, &before);
    }
    if (sched_setscheduler(0, beam ? SCHED_FIFO : policy, beam ? &above : &before))
        fprintf(stderr, "LCDPHASE callback priority unchanged\n");
    raised = beam;
}

static int n3_lcd_vsync(void *dev, void *event, void *user)
{
    (void)dev; (void)event; (void)user;
    static uint64_t last;
    const uint64_t at = now_us();
    if (n3_lcd && at - last > N3_LCD_LONG_US) __atomic_store_n(&n3_lcd->quiet_until, 0, __ATOMIC_RELEASE);
    last = at;
    if (n3_lcd && __atomic_load_n(&n3_lcd->good, __ATOMIC_RELAXED))
        n3_lcd_stamp(n3_lcd->vsync, &n3_lcd->vs_index, at);
    if (n3_lcd) n3_lcd_callback_priority(__atomic_load_n(&n3_lcd->beam, __ATOMIC_RELAXED));
    return 0;
}

static int n3_lcd_matches(int fd, const n3_lcd_req *expected)
{
    n3_lcd_req current = {0};
    return ioctl(fd, 0xc4204424UL, &current) == 0 &&
           memcmp(current.timing, expected->timing, sizeof current.timing) == 0;
}

static int n3_lcd_apply(int fd, const n3_lcd_req *expected)
{
    n3_lcd_req request = *expected;
    if (__atomic_exchange_n(&n3_lcd->beam_since, 0, __ATOMIC_ACQ_REL)) usleep(N3_LCD_FINISH_US);
    __atomic_store_n(&n3_lcd->quiet_until, now_us() + N3_LCD_QUIET_US, __ATOMIC_RELEASE);
    int rc = ioctl(fd, 0xc4204423UL, &request);
    usleep(60000);
    return rc == 0 && n3_lcd_matches(fd, expected);
}

static int n3_lcd_angle(const uint64_t *samples, uint64_t at, double period, double *angle)
{
    double x = 0, y = 0;
    unsigned count = 0;
    for (unsigned i = 0; i < N3_LCD_SAMPLES; ++i) {
        uint64_t t = __atomic_load_n(&samples[i], __ATOMIC_ACQUIRE);
        if (!t || t > at || at - t > 600000u) continue;
        double a = N3_LCD_TAU * (double)(at - t) / period;
        x += cos(a);
        y -= sin(a);
        count++;
    }
    if (count < 20 || hypot(x, y) < 0.86 * count) return 0;
    *angle = atan2(y, x);
    return 1;
}

/* The last VSYNC up to at, 0 if unknown. From the pace of the last 600 ms: single callbacks are over 1 ms off. */
static uint64_t n3_lcd_last_vsync(uint64_t at)
{
    double a;
    if (!n3_lcd || !n3_lcd_angle(n3_lcd->vsync, at, N3_LCD_NTSC_US, &a)) return 0;
    return at - (uint64_t)fmod(N3_LCD_NTSC_US - a * N3_LCD_NTSC_US / N3_LCD_TAU, N3_LCD_NTSC_US);
}

static int n3_lcd_live(pid_t owner)
{
    return getppid() == owner && !__atomic_load_n(&n3_lcd->stop, __ATOMIC_ACQUIRE);
}

/* What the renderer reports: 0 turned off or gone, 1 a short loss, 2 stable NTSC.
 * Each timing change can blank the LCD for about 70 ms, so a short loss keeps the timing. */
#define N3_LCD_FRESH_US 250000u
#define N3_LCD_HOLD_US 3000000u
static int n3_lcd_signal(uint64_t good, uint64_t at, int owned)
{
    if (!good) return 0;
    const uint64_t age = at > good ? at - good : 0;
    if (age < N3_LCD_FRESH_US) return 2;
    return owned && age < N3_LCD_HOLD_US;
}

static void n3_lcd_own(int owned)
{
    __atomic_store_n(&n3_lcd->owned, owned, __ATOMIC_RELEASE);
}

static void n3_lcd_timings(n3_lcd_req *stock, n3_lcd_req *tuned)
{
    *stock = (n3_lcd_req){ .timing = {148500,1920,2110,2112,2200,0,1080,1092,1094,1125,0,0,0} };
    *tuned = *stock;
    for (int i = 2; i <= 4; ++i) tuned->timing[i] -= 55;
    for (int i = 7; i <= 9; ++i) tuned->timing[i] += 30;
}

static void n3_lcd_control(pid_t owner)
{
    signal(SIGTERM, SIG_IGN);
    signal(SIGINT, SIG_IGN);
    signal(SIGHUP, SIG_IGN);
    int fd = open("/dev/dji_display", O_RDWR | O_CLOEXEC);
    if (fd < 0) return;

    n3_lcd_req stock, tuned;
    n3_lcd_timings(&stock, &tuned);
    if (n3_lcd_matches(fd, &tuned)) /* a session that was killed left it behind */
        fprintf(stderr, "LCDPHASE %s left by an earlier session\n", n3_lcd_apply(fd, &stock) ? "restored 60 Hz" : "restore failed");

    int owned = 0, hits = 0, beam = 0;
    uint64_t next = now_us(), stable_since = 0, drift_since = 0, locked_at = 0;
    while (n3_lcd_live(owner)) {
        uint64_t at = now_us(), good = __atomic_load_n(&n3_lcd->good, __ATOMIC_ACQUIRE);
        const int wanted = __atomic_load_n(&n3_lcd->beam, __ATOMIC_ACQUIRE);
        if (beam != wanted) {
            if (owned) {
                if (!n3_lcd_apply(fd, &stock)) break;
                fprintf(stderr, "LCDPHASE restored 60 Hz (another phase wanted)\n");
                n3_lcd_own(owned = 0);
            }
            beam = wanted;
            hits = 0;
            drift_since = 0;
            next = at + 1000000u;
        }
        const int signal_state = n3_lcd_signal(good, at, owned);
        if (signal_state < 2) {
            stable_since = drift_since = 0;
            hits = 0;
            if (owned && !signal_state) {
                if (!n3_lcd_apply(fd, &stock)) break;
                fprintf(stderr, "LCDPHASE restored 60 Hz (inactive)\n");
                n3_lcd_own(owned = 0);
            }
        } else {
            if (!stable_since) stable_since = at;
            double p, v;
            if (at >= next && at - stable_since >= 3000000u &&
                n3_lcd_angle(n3_lcd->push, at, N3_LCD_NTSC_US, &p) &&
                n3_lcd_angle(n3_lcd->vsync, at, owned ? N3_LCD_NTSC_US : N3_LCD_STOCK_US, &v)) {
                const double period = owned ? N3_LCD_NTSC_US : N3_LCD_STOCK_US;
                double phase = fmod(period + (v - p) * period / N3_LCD_TAU, period);
                if (owned) {
                    if (phase < (beam ? N3_LCD_BEAM_MIN : N3_LCD_PHASE_MIN) || phase > (beam ? N3_LCD_BEAM_MAX : N3_LCD_PHASE_MAX)) {
                        if (!drift_since) drift_since = at;
                    } else {
                        drift_since = 0;
                    }
                    if (drift_since && at - drift_since >= 6000000u && at - locked_at >= N3_LCD_RELOCK_US) {
                        if (!n3_lcd_apply(fd, &stock)) break;
                        fprintf(stderr, "LCDPHASE restored 60 Hz (recalibrating, phase %.0f us)\n", phase);
                        n3_lcd_own(owned = hits = 0);
                        drift_since = 0;
                        next = at + 1000000u;
                    }
                } else {
                    hits = fabs(phase - (beam ? N3_LCD_BEAM_TARGET : N3_LCD_TARGET)) < 400.0 ? hits + 1 : 0;
                    if (hits >= 2 && n3_lcd_live(owner) &&
                        __atomic_load_n(&n3_lcd->good, __ATOMIC_ACQUIRE)) {
                        if (!n3_lcd_matches(fd, &stock)) {
                            fprintf(stderr, "LCDPHASE skipped unsupported timing\n");
                            break;
                        }
                        locked_at = at;
                        n3_lcd_own(owned = 1); /* Restore even if the change succeeded but readback failed. */
                        if (!n3_lcd_apply(fd, &tuned)) break;
                        fprintf(stderr, "LCDPHASE locked 59.94006 Hz%s (prior phase %.0f us)\n", beam ? " for Beam" : "", phase);
                        if (beam) __atomic_store_n(&n3_lcd->beam_since, now_us(), __ATOMIC_RELEASE);
                        next = at + 1000000u;
                    }
                }
            }
        }
        usleep(45000);
    }

    if (owned) {
        int restored = n3_lcd_apply(fd, &stock) || n3_lcd_apply(fd, &stock);
        if (restored) n3_lcd_own(0);
        fprintf(stderr, "LCDPHASE %s on exit\n", restored ? "restored 60 Hz" : "restore failed");
    }
    close(fd);
}

static void n3_lcd_start(void)
{
    n3_lcd = mmap(NULL, sizeof *n3_lcd, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
    if (n3_lcd == MAP_FAILED) { n3_lcd = NULL; return; }
    pid_t owner = getpid();
    n3_lcd_watcher = fork();
    if (n3_lcd_watcher == 0) {
        prctl(PR_SET_NAME, "n3_lcd_watch", 0, 0, 0); /* pkill -x of the renderer must not take it along */
        n3_lcd_control(owner);
        _exit(0);
    }
    if (n3_lcd_watcher < 0) { munmap(n3_lcd, sizeof *n3_lcd); n3_lcd = NULL; }
}

/* 1 with every stable NTSC field; 0 only to give the stock timing back at once. */
static void n3_lcd_enable(int good)
{
    if (n3_lcd) __atomic_store_n(&n3_lcd->good, good ? now_us() : 0, __ATOMIC_RELEASE);
}

/* 1 while a timing change is under way: the renderer leaves the display alone. */
static int n3_lcd_quiet(void)
{
    return n3_lcd && now_us() < __atomic_load_n(&n3_lcd->quiet_until, __ATOMIC_ACQUIRE);
}

/* The phase for Beam or for complete frames. Another one costs two timing changes, so with the LCD already
 * adjusted it waits until the menu is closed: the setting may still be on its way to the next value. */
static void n3_lcd_want_beam(int beam, int menu_open)
{
    if (n3_lcd && !(menu_open && __atomic_load_n(&n3_lcd->owned, __ATOMIC_ACQUIRE)))
        __atomic_store_n(&n3_lcd->beam, beam, __ATOMIC_RELEASE);
}

/* 1 while the LCD runs at the phase for Beam and its VSYNCs are known. */
static int n3_lcd_beam_ready(uint64_t at)
{
    const uint64_t since = n3_lcd ? __atomic_load_n(&n3_lcd->beam_since, __ATOMIC_ACQUIRE) : 0;
    return since && at > since && at - since > N3_LCD_SETTLE_US;
}

/* A field on its way to the LCD: when it was pushed and when it ended. */
static void n3_lcd_submitted(uint64_t pushed, uint64_t ended)
{
    if (n3_lcd && __atomic_load_n(&n3_lcd->good, __ATOMIC_RELAXED))
        n3_lcd_stamp(n3_lcd->push, &n3_lcd->put_index, __atomic_load_n(&n3_lcd->beam, __ATOMIC_ACQUIRE) ? ended : pushed);
}

static void n3_lcd_stop(void)
{
    if (!n3_lcd || n3_lcd_watcher <= 0) return;
    __atomic_store_n(&n3_lcd->stop, 1, __ATOMIC_RELEASE);
    for (unsigned i = 0; i < 30; ++i) {
        if (waitpid(n3_lcd_watcher, NULL, WNOHANG) != 0) {
            if (!__atomic_load_n(&n3_lcd->owned, __ATOMIC_ACQUIRE)) return;
            /* It was killed or gave up with the LCD off its stock timing. */
            n3_lcd_req stock, tuned;
            n3_lcd_timings(&stock, &tuned);
            const int fd = open("/dev/dji_display", O_RDWR | O_CLOEXEC);
            const int restored = fd >= 0 && (n3_lcd_apply(fd, &stock) || n3_lcd_apply(fd, &stock));
            if (fd >= 0) close(fd);
            fprintf(stderr, "LCDPHASE %s without its watcher\n", restored ? "restored 60 Hz" : "restore failed");
            return;
        }
        usleep(10000);
    }
}
#endif
