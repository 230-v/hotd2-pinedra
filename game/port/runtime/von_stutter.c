/* von_stutter.c (Virtual-On, 2026-12-28): stutter.log beside the program: each second in which frames came late, with what was late (the game's
   own work, the graphics core, something else) and who had the processors meanwhile. On the MiSTer only; the run before is stutter.old.
   A thread of low priority on the worker's core reads /proc once a second; the game thread only counts (pnd_speed.c, acct_frame).
   VON_STUTTER=0: off */
#define _GNU_SOURCE
#include <dirent.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

volatile unsigned von_late_game, von_late_core, von_late_other, von_late_worst;     /* the game thread's: V-blanks lost by cause; us, the longest frame */
extern unsigned long port_frames;

#ifdef __arm__
#define PROCS 512
#define LINES 3000                               /* at most, a run */
struct proc { int pid; unsigned seen; unsigned long long ticks, used; char name[32]; };
static struct proc procs[PROCS];
static unsigned turn;
static FILE *out;

static int slurp(const char *path, char *b, size_t size)
{
    FILE *f = fopen(path, "r");
    if (!f) return 0;
    const size_t n = fread(b, 1, size - 1, f);
    fclose(f);
    b[n] = 0;
    return (int)n;
}

/* every process's processor time since the last call, in ticks of 10 ms (kernel threads are processes here too) */
static void look(void)
{
    DIR *d = opendir("/proc");
    if (!d) return;
    turn++;
    for (struct dirent *e; (e = readdir(d));) {
        const int pid = atoi(e->d_name);
        char path[40], b[512], *open_, *close_;
        if (pid <= 0) continue;
        snprintf(path, sizeof path, "/proc/%d/stat", pid);
        if (!slurp(path, b, sizeof b) || !(open_ = strchr(b, '(')) || !(close_ = strrchr(b, ')'))) continue;
        unsigned long long user = 0, sys = 0;
        if (sscanf(close_ + 2, "%*c %*d %*d %*d %*d %*d %*u %*u %*u %*u %*u %llu %llu", &user, &sys) != 2) continue;
        struct proc *p = 0, *room = 0;
        for (int i = 0; i < PROCS && !p; i++) {
            if (procs[i].pid == pid) p = &procs[i];
            else if (!room && procs[i].seen + 1 < turn) room = &procs[i];       /* (never used, or gone) */
        }
        const int is_new = !p;
        if (!p && !(p = room)) continue;
        *close_ = 0;
        snprintf(p->name, sizeof p->name, "%.31s", open_ + 1);
        p->used = is_new || user + sys < p->ticks ? 0 : user + sys - p->ticks;
        p->ticks = user + sys, p->pid = pid, p->seen = turn;
    }
    closedir(d);
}

static void cores(unsigned long long busy[2], unsigned long long all[2])
{
    char b[1024];
    if (!slurp("/proc/stat", b, sizeof b)) return;
    for (int c = 0; c < 2; c++) {
        char key[8]; unsigned long long v[8] = { 0 };
        snprintf(key, sizeof key, "cpu%d ", c);
        const char *s = strstr(b, key);
        if (!s) continue;
        sscanf(s + 5, "%llu %llu %llu %llu %llu %llu %llu %llu", v, v + 1, v + 2, v + 3, v + 4, v + 5, v + 6, v + 7);
        all[c] = 0;
        for (int i = 0; i < 8; i++) all[c] += v[i];
        busy[c] = all[c] - v[3] - v[4];
    }
}

static unsigned long long usb(void)              /* the USB port's interrupts so far: pads, Bluetooth, network sticks */
{
    static char b[8192];
    unsigned long long n = 0;
    if (!slurp("/proc/interrupts", b, sizeof b)) return 0;
    for (char *s = strtok(b, "\n"); s; s = strtok(0, "\n")) {
        unsigned long long x, y;
        if (strstr(s, "usb") && sscanf(s, " %*[^:]: %llu %llu", &x, &y) == 2) n += x + y;
    }
    return n;
}

/* this program's own threads, by their numbers: how much of a processor each had in this second */
static int threads(char *line, int size, double secs)
{
    static struct { int id; unsigned long long ticks; } was[32];
    int n = 0;
    DIR *d = opendir("/proc/self/task");
    struct dirent *e;
    while (d && (e = readdir(d))) {
        char path[64], b[512];
        const int id = atoi(e->d_name);
        unsigned long long u, k;
        if (id <= 0) continue;
        snprintf(path, sizeof path, "/proc/self/task/%d/stat", id);
        if (!slurp(path, b, sizeof b)) continue;
        const char *p = strrchr(b, ')');
        if (!p || sscanf(p + 1, " %*c %*d %*d %*d %*d %*d %*u %*u %*u %*u %*u %llu %llu", &u, &k) != 2) continue;
        int i = 0;
        while (i < 31 && was[i].id && was[i].id != id) i++;
        const double pc = was[i].id == id ? (double)(u + k - was[i].ticks) / secs : 0;
        was[i].id = id, was[i].ticks = u + k;
        if (pc >= 1 && n < size - 32) n += snprintf(line + n, (size_t)(size - n), " %.15s+%d %.0f %%", "thread", id - getpid(), pc);
    }
    if (d) closedir(d);
    return n;
}
static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (double)t.tv_sec + t.tv_nsec / 1e9; }

static void *watch(void *arg)
{
    extern void pnd_place(int core, int realtime);
    unsigned long long busy[2] = { 0 }, all[2] = { 0 }, was_busy[2], was_all[2], irq = 0, was_irq;
    unsigned g = von_late_game, c = von_late_core, o = von_late_other, lines = 0;
    unsigned long f = port_frames;
    double t = now();
    const int me = getpid();
    (void)arg;
    pnd_place(1, 0);
    setpriority(PRIO_PROCESS, (id_t)syscall(SYS_gettid), 10);
    look(), cores(busy, all), irq = usb();
    while (lines < LINES) {
        sleep(1);
        memcpy(was_busy, busy, sizeof busy), memcpy(was_all, all, sizeof all), was_irq = irq;
        look(), cores(busy, all), irq = usb();
        const double t1 = now(), secs = t1 - t;
        const unsigned long f1 = port_frames;
        const unsigned g1 = von_late_game, c1 = von_late_core, o1 = von_late_other;
        char ours[256] = "";
        threads(ours, sizeof ours, secs);
        if (g1 != g || c1 != c || o1 != o) {
            char when[16] = "", line[512], most[32] = "";
            const unsigned worst = __atomic_exchange_n(&von_late_worst, 0, __ATOMIC_RELAXED);
            if (worst) snprintf(most, sizeof most, ", longest %.0f ms", worst / 1000.0);     /* (0: told with the second before) */
            time_t at = time(0); struct tm tm;
            if (localtime_r(&at, &tm)) strftime(when, sizeof when, "%H:%M:%S", &tm);
            double pct[2];
            for (int i = 0; i < 2; i++) pct[i] = all[i] > was_all[i] ? 100.0 * (double)(busy[i] - was_busy[i]) / (double)(all[i] - was_all[i]) : 0;
            int n = snprintf(line, sizeof line, "%s frames %lu-%lu: %u late (the game's work %u, the graphics core %u, other %u)%s; cores busy %.0f %% %.0f %%; USB %.0f/s; others:",
                             when, f, f1, g1 - g + c1 - c + o1 - o, g1 - g, c1 - c, o1 - o, most, pct[0], pct[1], (double)(irq - was_irq) / secs);
            for (int k = 0; k < 5; k++) {
                struct proc *top = 0;
                for (int i = 0; i < PROCS; i++)
                    if (procs[i].seen == turn && procs[i].pid != me && procs[i].used && (!top || procs[i].used > top->used)) top = &procs[i];
                if (!top) { if (!k) n += snprintf(line + n, sizeof line - (size_t)n, " none"); break; }
                n += snprintf(line + n, sizeof line - (size_t)n, "%s %s %.0f %%", k ? "," : "", top->name, (double)top->used / secs);
                top->used = 0;
            }
            fprintf(out, "%s; ours:%s\n", line, ours), fflush(out), lines++;
        }
        g = g1, c = c1, o = o1, f = f1, t = t1;
    }
    fprintf(out, "(no more lines in this run)\n");
    fclose(out);
    return 0;
}

void von_stutter_start(void)
{
    const char *e = getenv("VON_STUTTER");
    pthread_t t;
    if (e && !atoi(e)) return;
    rename("stutter.log", "stutter.old");
    if (!(out = fopen("stutter.log", "w"))) return;
    fprintf(out, "Seconds with late frames. others: the busiest other programs, each in %% of one processor core. The game runs on the second core.\n");
    fflush(out);
    if (pthread_create(&t, 0, watch, 0) == 0) pthread_detach(t);
}
#else
void von_stutter_start(void) { }
#endif
