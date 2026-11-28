/*
 * FIT3143 Lab 3 - common.c : argument parsing, MPI datatypes, RNG, small helpers.
 */
#define _POSIX_C_SOURCE 200809L
#include "common.h"
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <time.h>
#include <stddef.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/resource.h>

static void usage(void) {
    fprintf(stderr,
        "Usage: lab3_<N>_<B> -m ROWS -n COLS [options]\n"
        "  -c cycles (20)            -p period_sec (1.0)\n"
        "  -s sim_sec_per_cycle (10) -v validity_sim_sec (30)\n"
        "  -k ports (6)              -t threshold (2)\n"
        "  -M random|scenario        -r seed (12345)\n"
        "  -a p_arrive (0.3)         -d p_depart (0.1)\n"
        "  -T timeout_sec (2.0, N2)  -C calib_iters (50)\n"
        "  -o outdir (results)       -L run_label (run)\n"
        "  -P poll_us (200; 0 = busy-poll without sleeping)\n"
        "Process count must be ROWS*COLS + 1.\n");
}

static int to_int(const char *s, int *out) {
    char *end; errno = 0;
    long v = strtol(s, &end, 10);
    if (errno || end == s || *end != '\0' || v < -2147483647L || v > 2147483647L) return -1;
    *out = (int)v; return 0;
}
static int to_double(const char *s, double *out) {
    char *end; errno = 0;
    double v = strtod(s, &end);
    if (errno || end == s || *end != '\0') return -1;
    *out = v; return 0;
}

int parse_args(int argc, char **argv, Config *cfg, int rank) {
    memset(cfg, 0, sizeof(*cfg));
    cfg->rows = -1; cfg->cols = -1;
    cfg->cycles = 20; cfg->period_sec = 1.0; cfg->sim_sec_per_cycle = 10.0;
    cfg->validity_sim_sec = 30.0; cfg->k = 6; cfg->threshold = 2;
    cfg->mode = MODE_RANDOM; cfg->seed = 12345ULL;
    cfg->p_arrive = 0.3; cfg->p_depart = 0.1; cfg->timeout_sec = 2.0;
    cfg->calib_iters = 50; cfg->poll_us = POLL_SLEEP_US_DEFAULT;
    strcpy(cfg->outdir, "results"); strcpy(cfg->label, "run");

    int ok = 1, iv; double dv;
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (a[0] != '-' || a[1] == '\0' || a[2] != '\0' || i + 1 >= argc) { ok = 0; break; }
        const char *v = argv[++i];
        switch (a[1]) {
        case 'm': if (to_int(v, &iv) || iv < 1) ok = 0; else cfg->rows = iv; break;
        case 'n': if (to_int(v, &iv) || iv < 1) ok = 0; else cfg->cols = iv; break;
        case 'c': if (to_int(v, &iv) || iv < 1) ok = 0; else cfg->cycles = iv; break;
        case 'k': if (to_int(v, &iv) || iv < 1 || iv > MAX_PORTS) ok = 0; else cfg->k = iv; break;
        case 't': if (to_int(v, &iv) || iv < 1) ok = 0; else cfg->threshold = iv; break;
        case 'C': if (to_int(v, &iv) || iv < 1) ok = 0; else cfg->calib_iters = iv; break;
        case 'P': if (to_int(v, &iv) || iv < 0 || iv > 100000) ok = 0; else cfg->poll_us = iv; break;
        case 'p': if (to_double(v, &dv) || dv <= 0) ok = 0; else cfg->period_sec = dv; break;
        case 's': if (to_double(v, &dv) || dv <= 0) ok = 0; else cfg->sim_sec_per_cycle = dv; break;
        case 'v': if (to_double(v, &dv) || dv <= 0) ok = 0; else cfg->validity_sim_sec = dv; break;
        case 'a': if (to_double(v, &dv) || dv < 0 || dv > 1) ok = 0; else cfg->p_arrive = dv; break;
        case 'd': if (to_double(v, &dv) || dv < 0 || dv > 1) ok = 0; else cfg->p_depart = dv; break;
        case 'T': if (to_double(v, &dv) || dv <= 0) ok = 0; else cfg->timeout_sec = dv; break;
        case 'r': { char *end; errno = 0; unsigned long long s = strtoull(v, &end, 10);
                    if (errno || end == v || *end) ok = 0; else cfg->seed = s; } break;
        case 'M':
            if (!strcmp(v, "random")) cfg->mode = MODE_RANDOM;
            else if (!strcmp(v, "scenario")) cfg->mode = MODE_SCENARIO;
            else ok = 0;
            break;
        case 'o': if (strlen(v) >= sizeof(cfg->outdir)) ok = 0; else strcpy(cfg->outdir, v); break;
        case 'L': if (strlen(v) >= sizeof(cfg->label)) ok = 0; else strcpy(cfg->label, v); break;
        default: ok = 0;
        }
        if (!ok) break;
    }
    if (ok && (cfg->rows < 1 || cfg->cols < 1)) ok = 0;
    if (ok && cfg->threshold > cfg->k) ok = 0;
    if (ok && cfg->mode == MODE_SCENARIO && !(cfg->rows == 3 && cfg->cols == 3 && cfg->k == 6)) {
        if (rank == 0) fprintf(stderr, "Scenario mode is defined for a 3x3 grid with k=6.\n");
        ok = 0;
    }
    if (ok) g_poll_us = cfg->poll_us;
    if (!ok && rank == 0) usage();
    return ok ? 0 : -1;
}

void create_msg_types(MsgTypes *mt) {
    int bl[2]; MPI_Aint disp[2]; MPI_Datatype ty[2] = {MPI_INT, MPI_DOUBLE};

    bl[0] = REPORT_NINTS; bl[1] = 1;
    disp[0] = offsetof(Report, report_id); disp[1] = offsetof(Report, t_send);
    MPI_Datatype tmp;
    MPI_Type_create_struct(2, bl, disp, ty, &tmp);
    MPI_Type_create_resized(tmp, 0, sizeof(Report), &mt->report_t);
    MPI_Type_free(&tmp);
    MPI_Type_commit(&mt->report_t);

    bl[0] = BREPLY_NINTS; bl[1] = 1;
    disp[0] = offsetof(BaseReply, report_id); disp[1] = offsetof(BaseReply, t_echo);
    MPI_Type_create_struct(2, bl, disp, ty, &tmp);
    MPI_Type_create_resized(tmp, 0, sizeof(BaseReply), &mt->breply_t);
    MPI_Type_free(&tmp);
    MPI_Type_commit(&mt->breply_t);

    MPI_Type_size(mt->report_t, &mt->sz_report);
    MPI_Type_size(mt->breply_t, &mt->sz_breply);
    int si; MPI_Type_size(MPI_INT, &si);
    mt->sz_int = si; mt->sz_nbreq = 3 * si; mt->sz_nbrep = 4 * si; mt->sz_ack = ACK_NINTS * si;
}

void free_msg_types(MsgTypes *mt) {
    MPI_Type_free(&mt->report_t);
    MPI_Type_free(&mt->breply_t);
}

double validity_real_sec(const Config *cfg) {
    return cfg->validity_sim_sec / cfg->sim_sec_per_cycle * cfg->period_sec;
}

uint64_t splitmix64(uint64_t *state) {
    uint64_t z = (*state += 0x9E3779B97F4A7C15ULL);
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
    return z ^ (z >> 31);
}
/* distinct, well-mixed seed per (node, port); no additive collisions */
uint64_t mix_seed(uint64_t seed, int node, int port) {
    uint64_t s = seed;
    uint64_t a = splitmix64(&s);
    s = a ^ ((uint64_t)(uint32_t)node << 32 | (uint32_t)port);
    return splitmix64(&s);
}
double rng_uniform(uint64_t *state) {
    return (splitmix64(state) >> 11) * (1.0 / 9007199254740992.0);
}

int node_neighbours(const Config *cfg, int node, int nb[MAX_NB]) {
    int r = node / cfg->cols, c = node % cfg->cols, cnt = 0;
    nb[DIR_UP]    = (r > 0)              ? node - cfg->cols : -1;
    nb[DIR_DOWN]  = (r < cfg->rows - 1)  ? node + cfg->cols : -1;
    nb[DIR_LEFT]  = (c > 0)              ? node - 1 : -1;
    nb[DIR_RIGHT] = (c < cfg->cols - 1)  ? node + 1 : -1;
    for (int d = 0; d < MAX_NB; d++) if (nb[d] >= 0) cnt++;
    return cnt;
}

int manhattan(const Config *cfg, int a, int b) {
    int ra = a / cfg->cols, ca = a % cfg->cols, rb = b / cfg->cols, cb = b % cfg->cols;
    return abs(ra - rb) + abs(ca - cb);
}

void fill_datetime(int *y, int *mo, int *d, int *h, int *mi, int *s) {
    time_t now = time(NULL); struct tm tmv;
    localtime_r(&now, &tmv);
    *y = tmv.tm_year + 1900; *mo = tmv.tm_mon + 1; *d = tmv.tm_mday;
    *h = tmv.tm_hour; *mi = tmv.tm_min; *s = tmv.tm_sec;
}

FILE *open_out(const Config *cfg, const char *suffix) {
    mkdir(cfg->outdir, 0755);               /* ignore EEXIST */
    char path[512];
    snprintf(path, sizeof(path), "%s/%s_%s", cfg->outdir, cfg->label, suffix);
    FILE *f = fopen(path, "w");
    if (!f) fprintf(stderr, "ERROR: cannot open %s: %s\n", path, strerror(errno));
    return f;
}

int g_poll_us = POLL_SLEEP_US_DEFAULT;
void poll_idle(void) { if (g_poll_us > 0) sleep_us(g_poll_us); }

double cpu_seconds(void) {
    struct rusage ru; getrusage(RUSAGE_SELF, &ru);
    return ru.ru_utime.tv_sec + ru.ru_utime.tv_usec * 1e-6 + ru.ru_stime.tv_sec + ru.ru_stime.tv_usec * 1e-6;
}

/* host row written at start (cpu_start < 0) or CPU/wall row of the simulation phase at the end */
void log_resources(FILE *f, int rank, double t_start_wall, double cpu_start) {
    if (cpu_start < 0) {
        char host[MPI_MAX_PROCESSOR_NAME]; int len;
        MPI_Get_processor_name(host, &len);
        fprintf(f, "event,host,%d,,,,%s\n", rank, host);
    } else {
        fprintf(f, "event,cpu,%d,,,,cpu_s=%.4f;wall_s=%.4f;poll_us=%d\n", rank,
                cpu_seconds() - cpu_start, MPI_Wtime() - t_start_wall, g_poll_us);
    }
}

void sleep_us(long us) {
    struct timespec ts = { us / 1000000L, (us % 1000000L) * 1000L };
    nanosleep(&ts, NULL);
}

int cmp_double(const void *a, const void *b) {
    double x = *(const double *)a, y = *(const double *)b;
    return (x > y) - (x < y);
}

/* sorts v in place */
void summarise(double *v, int n, double *median, double *p95, double *mean) {
    if (n <= 0) { *median = *p95 = *mean = 0; return; }
    qsort(v, n, sizeof(double), cmp_double);
    double s = 0; for (int i = 0; i < n; i++) s += v[i];
    *mean = s / n;
    *median = (n % 2) ? v[n / 2] : 0.5 * (v[n / 2 - 1] + v[n / 2]);
    int idx = (int)(0.95 * (n - 1) + 0.5); if (idx >= n) idx = n - 1;
    *p95 = v[idx];
}

/* ---------------- send pool ---------------- */
int pool_init(SendPool *p, int n) {
    p->s = calloc((size_t)n, sizeof(SendSlot));
    if (!p->s) { fprintf(stderr, "ERROR: pool allocation failed\n"); return -1; }
    p->n = n; p->peak = 0; p->waits = 0;
    for (int i = 0; i < n; i++) p->s[i].req = MPI_REQUEST_NULL;
    return 0;
}
int pool_busy(SendPool *p) {
    int busy = 0;
    for (int i = 0; i < p->n; i++) if (p->s[i].used) {
        int done = 0; MPI_Test(&p->s[i].req, &done, MPI_STATUS_IGNORE);
        if (done) p->s[i].used = 0; else busy++;
    }
    return busy;
}
static void pool_note_peak(SendPool *p) {
    int used = 0;
    for (int i = 0; i < p->n; i++) used += p->s[i].used;
    if (used > p->peak) p->peak = used;
}
SendSlot *pool_get(SendPool *p) {
    int waited = 0;
    for (;;) {
        for (int i = 0; i < p->n; i++) {
            int take = !p->s[i].used;
            if (!take) { int done = 0; MPI_Test(&p->s[i].req, &done, MPI_STATUS_IGNORE); take = done; }
            if (take) { p->s[i].used = 1; if (waited) p->waits++; pool_note_peak(p); return &p->s[i]; }
        }
        waited = 1;
        poll_idle();                       /* all slots in flight: let them progress */
    }
}
void pool_waitall(SendPool *p) {
    for (int i = 0; i < p->n; i++) if (p->s[i].used) {
        MPI_Wait(&p->s[i].req, MPI_STATUS_IGNORE); p->s[i].used = 0;
    }
}
void pool_free(SendPool *p) { free(p->s); p->s = NULL; p->n = 0; }
