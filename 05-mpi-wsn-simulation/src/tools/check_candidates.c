/*
 * FIT3143 Lab 3 - offline checker for the base station's candidate computation (C version).
 *
 * Independently replays <label>_base_reports.csv (in base receive order, using the base's own
 * receive times) with the locked rule from DESIGN_LOCKED.md section 1.3, and compares every
 * computed status / candidate list with what the base station actually replied.
 * (tools/check_candidates.py is a second, independent implementation of the same rule.)
 *
 * usage: check_candidates <outdir> <label>
 * exit code 0 = all reports match, 1 = at least one mismatch, 2 = input problem
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <math.h>

#define MAXF 40
#define MAXLINE 4096

static int rows, cols, thr, kports;
static double W;

/* split a CSV line on commas, keeping empty fields; returns field count */
static int split(char *line, char *f[], int maxf) {
    int n = 0;
    line[strcspn(line, "\r\n")] = '\0';
    f[n++] = line;
    for (char *p = line; *p && n < maxf; p++)
        if (*p == ',') { *p = '\0'; f[n++] = p + 1; }
    return n;
}
static int col(char *hdr[], int n, const char *name) {
    for (int i = 0; i < n; i++) if (!strcmp(hdr[i], name)) return i;
    return -1;
}
static int nbs(int x, int out[4]) {
    int r = x / cols, c = x % cols, k = 0;
    if (r > 0) out[k++] = x - cols;
    if (r < rows - 1) out[k++] = x + cols;
    if (c > 0) out[k++] = x - 1;
    if (c < cols - 1) out[k++] = x + 1;
    return k;
}
static int manhattan(int a, int b) {
    return abs(a / cols - b / cols) + abs(a % cols - b % cols);
}
static int valid(double t, double now) { return t >= 0 && now - t <= W; }

/* strict conversions: the whole field must be a number, otherwise -> input problem (exit 2) */
static int to_int(const char *s, int *out) {
    char *end; errno = 0;
    long v = strtol(s, &end, 10);
    if (errno || end == s || *end != '\0' || v < -2147483647L || v > 2147483647L) return -1;
    *out = (int)v; return 0;
}
static int to_dbl(const char *s, double *out) {
    char *end; errno = 0;
    double v = strtod(s, &end);
    if (errno || end == s || *end != '\0' || !isfinite(v)) return -1;
    *out = v; return 0;
}

int main(int argc, char **argv) {
    if (argc != 3) { fprintf(stderr, "usage: %s <outdir> <label>\n", argv[0]); return 2; }
    char path[1024], line[MAXLINE], hline[MAXLINE];
    char *h[MAXF], *f[MAXF];

    /* ---- configuration from the summary file ---- */
    snprintf(path, sizeof(path), "%s/%s_base_summary.csv", argv[1], argv[2]);
    FILE *fs = fopen(path, "r");
    if (!fs) { printf("input problem: cannot open %s\n", path); return 2; }
    if (!fgets(hline, sizeof(hline), fs) || !fgets(line, sizeof(line), fs)) { fclose(fs); printf("input problem: empty summary\n"); return 2; }
    fclose(fs);
    int nh = split(hline, h, MAXF), nf = split(line, f, MAXF);
    int ir = col(h, nh, "rows"), ic = col(h, nh, "cols"), it = col(h, nh, "threshold"),
        iv = col(h, nh, "validity_sim_sec"), is = col(h, nh, "sim_sec_per_cycle"), ip = col(h, nh, "period_sec"),
        ik = col(h, nh, "k");
    if (ir < 0 || ic < 0 || it < 0 || iv < 0 || is < 0 || ip < 0 || ik < 0 || nf != nh) { printf("input problem: summary columns\n"); return 2; }
    double vs, ss, ps;
    if (to_int(f[ir], &rows) || to_int(f[ic], &cols) || to_int(f[it], &thr) || to_int(f[ik], &kports) ||
        to_dbl(f[iv], &vs) || to_dbl(f[is], &ss) || to_dbl(f[ip], &ps)) {
        printf("input problem: non-numeric value in summary (rows/cols/threshold/validity/sim_sec/period)\n"); return 2;
    }
    if (rows < 1 || cols < 1 || thr < 1 || kports < thr || vs <= 0 || ss <= 0 || ps <= 0 || rows > 100000 / cols) {
        printf("input problem: out-of-range value in summary\n"); return 2;
    }
    W = vs / ss * ps;
    int N = rows * cols;

    double *last_self = malloc(sizeof(double) * N), *evid = malloc(sizeof(double) * N);
    int *cand = malloc(sizeof(int) * N);
    if (!last_self || !evid || !cand) { printf("input problem: memory\n"); return 2; }
    for (int i = 0; i < N; i++) { last_self[i] = -1; evid[i] = -1; }

    /* ---- replay the reports ---- */
    snprintf(path, sizeof(path), "%s/%s_base_reports.csv", argv[1], argv[2]);
    FILE *fr = fopen(path, "r");
    if (!fr) { printf("input problem: cannot open %s\n", path); return 2; }
    if (!fgets(hline, sizeof(hline), fr)) { fclose(fr); printf("input problem: empty reports file\n"); return 2; }
    nh = split(hline, h, MAXF);
    int jt = col(h, nh, "base_time_s"), jn = col(h, nh, "node"), jnb = col(h, nh, "neighbours"),
        jst = col(h, nh, "status"), jc = col(h, nh, "candidates"), jid = col(h, nh, "report_id"),
        jnn = col(h, nh, "n_nb");
    if (jt < 0 || jn < 0 || jnb < 0 || jst < 0 || jc < 0 || jid < 0 || jnn < 0) { fclose(fr); printf("input problem: report columns\n"); return 2; }

    int checked = 0, mismatches = 0;
    while (fgets(line, sizeof(line), fr)) {
        nf = split(line, f, MAXF);
        if (nf != nh) { printf("input problem: malformed report row %d\n", checked + 1); fclose(fr); return 2; }
        double now; int R;
        if (to_dbl(f[jt], &now) || now < 0 || to_int(f[jn], &R) || R < 0 || R >= N) {
            printf("input problem: bad base_time_s/node in report row %d\n", checked + 1); fclose(fr); return 2;
        }
        last_self[R] = now; evid[R] = now;

        /* neighbour entries "node:free:STATUS|..." -> congestion evidence.
         * Manual split keeps empty entries (strtok would silently skip "||").
         * Rules: exactly two colons; integer fields; node in grid; OK -> 0 <= free <= k;
         * UNKNOWN -> free == -1 (sentinel written by the node on timeout); entry count == n_nb. */
        char nbuf[512];
        if (strlen(f[jnb]) >= sizeof(nbuf)) { printf("input problem: neighbour field too long in row %d\n", checked + 1); fclose(fr); return 2; }
        strcpy(nbuf, f[jnb]);
        int n_nb, entries = 0;
        if (to_int(f[jnn], &n_nb) || n_nb < 0 || n_nb > 4) { printf("input problem: bad n_nb in row %d\n", checked + 1); fclose(fr); return 2; }
        if (nbuf[0] != '\0') {
            char *tok = nbuf;
            for (;;) {
                char *bar = strchr(tok, '|');
                if (bar) *bar = '\0';
                char *c1 = strchr(tok, ':'), *c2 = c1 ? strchr(c1 + 1, ':') : NULL;
                int x, fr_, okfmt = tok[0] != '\0' && c1 && c2 && !strchr(c2 + 1, ':');
                if (okfmt) {
                    *c1 = '\0'; *c2 = '\0';
                    const char *st = c2 + 1;
                    int is_ok = !strcmp(st, "OK"), is_unk = !strcmp(st, "UNKNOWN");
                    okfmt = !to_int(tok, &x) && !to_int(c1 + 1, &fr_) && x >= 0 && x < N &&
                            ((is_ok && fr_ >= 0 && fr_ <= kports) || (is_unk && fr_ == -1));
                    if (okfmt && is_ok && fr_ < thr) evid[x] = now;
                    *c1 = ':'; *c2 = ':';
                }
                if (!okfmt) {
                    printf("input problem: bad neighbour entry '%s' in report row %d\n", tok, checked + 1); fclose(fr); return 2;
                }
                entries++;
                if (!bar) break;
                tok = bar + 1;
            }
        }
        if (entries != n_nb) {
            printf("input problem: %d neighbour entries but n_nb=%d in report row %d\n", entries, n_nb, checked + 1); fclose(fr); return 2;
        }

        int NR[4], nr = nbs(R, NR), nc = 0;
        for (int i = 0; i < N; i++) cand[i] = 0;
        for (int a = 0; a < nr; a++) {
            int n = NR[a];
            if (valid(last_self[n], now)) continue;
            int NN[4], k = nbs(n, NN);
            for (int b = 0; b < k; b++) {
                int x = NN[b], inNR = 0;
                for (int q = 0; q < nr; q++) if (NR[q] == x) inNR = 1;
                if (x == R || inNR || valid(evid[x], now)) continue;
                if (!cand[x]) { cand[x] = 1; nc++; }
            }
        }
        /* expected answer: all equally nearest candidates in ascending node id */
        char expect[256] = "", status_exp[16];
        if (nc == 0) strcpy(status_exp, "NONE_NEARBY");
        else {
            strcpy(status_exp, "CANDIDATES");
            int best = 1 << 30;
            for (int x = 0; x < N; x++) if (cand[x] && manhattan(R, x) < best) best = manhattan(R, x);
            int off = 0;
            for (int x = 0; x < N; x++) if (cand[x] && manhattan(R, x) == best)
                off += snprintf(expect + off, sizeof(expect) - off, "%s%d", off ? ";" : "", x);
        }
        if (strcmp(f[jst], status_exp) || strcmp(f[jc], expect)) {
            mismatches++;
            printf("MISMATCH report %s node %d t=%.3f: base=%s [%s]  checker=%s [%s]\n",
                   f[jid], R, now, f[jst], f[jc], status_exp, expect);
        }
        checked++;
    }
    fclose(fr);
    free(last_self); free(evid); free(cand);
    printf("checked %d reports, %d mismatches\n", checked, mismatches);
    return mismatches ? 1 : 0;
}
