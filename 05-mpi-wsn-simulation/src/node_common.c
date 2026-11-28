/*
 * FIT3143 Lab 3 - node_common.c : Task 1 shared logic (ports, scenario, investigation, report).
 */
#define _POSIX_C_SOURCE 200809L
#include "node_common.h"
#include <stdlib.h>
#include <string.h>
#include <omp.h>

/* ---------------- fixed 3x3 scenario (k = 6, run with -c 24) ----------------
 * Grid:  0 1 2 / 3 4 5 / 6 7 8 ; default 4 free ports. Each path has a window of >= 2 cycles so
 * that cycle-boundary skew between processes cannot hide it.
 *  c=0-1    all normal                                          -> path 1 (normal)
 *  c=2      8 & 7 congested, 5/4 free                           -> path 2 (local redirect)
 *  c=5-7    0,1,3 congested; 1 still has a free neighbour (2)   -> path 3 (base suggests node 2)
 *  c=8-10   2 also congested -> 1 reports                       -> path 4 (no nodes nearby)
 *  c=11-16  4,6,2 free again; 1 and 3 stop reporting; their reports
 *           expire after the validity window (~c13)             -> path 5 (expired -> 2,4,6)
 *  c=17-19  8 congested (7 from c16); node 5 delays replies (N2, window c16-19) -> path 6 (timeout -> UNKNOWN)
 *           Rule: a neighbour whose congestion a test depends on becomes congested one cycle early.
 *  c=17     node 2 congested only in this cycle; neighbours 1 (congested) and 5 (delayed):
 *           in N2 node 2 has recovered when the investigation times out -> cancelled
 *  c=18     node 4 congested only in this cycle; neighbour 3 replies "free", 5 is delayed:
 *           in N2 node 4 has recovered when the investigation completes -> cancelled BEFORE the
 *           redirect decision: no local redirect, no report.   (both: cross-cycle regression tests)
 *           In N1 node 5 answers immediately -> normal local redirects.
 */
static int scenario_free(int node, int c) {
    int f = 4;
    switch (node) {
    case 8: if (c == 2 || (c >= 17 && c <= 19)) f = 0; break;
    case 7: if (c == 2 || (c >= 16 && c <= 19)) f = 1; break;   /* from c16: neighbour of the c17-19 tests */
    case 3: if (c >= 3 && c <= 16) f = 0; break;
    case 4: if ((c >= 3 && c <= 10) || c == 18) f = 1; break;
    case 6: if (c >= 3 && c <= 10) f = 0; break;
    case 0: if (c >= 4 && c <= 16) f = 0; break;
    case 1: if (c >= 3 && c <= 18) f = 1; break;
    case 2: if ((c >= 8 && c <= 10) || c == 17) f = 0; break;
    default: break;
    }
    return f;
}
int scenario_reply_delay_active(const NodeState *s) {
    return s->cfg->mode == MODE_SCENARIO && s->node == 5 && s->cycle >= 16 && s->cycle <= 19;   /* starts one cycle early: robust to cycle-boundary skew */
}
double scenario_reply_delay_sec(void) { return 3.0; }

int node_state_init(NodeState *s, const Config *cfg, const MsgTypes *mt, MPI_Comm cart, int node, FILE *csv) {
    memset(s, 0, sizeof(*s));
    s->cfg = cfg; s->mt = mt; s->cart = cart; s->node = node;
    int coords[2];
    MPI_Cart_coords(cart, node, 2, coords);
    s->row = coords[0]; s->col = coords[1];
    /* neighbours from MPI_Cart_shift; MPI_PROC_NULL -> -1 */
    int src, dst;
    MPI_Cart_shift(cart, 0, 1, &src, &dst);
    s->nb[DIR_UP] = (src == MPI_PROC_NULL) ? -1 : src;
    s->nb[DIR_DOWN] = (dst == MPI_PROC_NULL) ? -1 : dst;
    MPI_Cart_shift(cart, 1, 1, &src, &dst);
    s->nb[DIR_LEFT] = (src == MPI_PROC_NULL) ? -1 : src;
    s->nb[DIR_RIGHT] = (dst == MPI_PROC_NULL) ? -1 : dst;
    for (int d = 0; d < MAX_NB; d++) if (s->nb[d] >= 0) s->n_nb++;

    /* sanity: virtual topology agrees with the row-major formula used by the base station */
    int chk[MAX_NB]; node_neighbours(cfg, node, chk);
    for (int d = 0; d < MAX_NB; d++) if (chk[d] != s->nb[d]) {
        fprintf(stderr, "ERROR: node %d neighbour mismatch (dir %d)\n", node, d); return -1;
    }

    for (int p = 0; p < cfg->k; p++) {
        s->rng[p] = mix_seed(cfg->seed, node, p);
        double q = (cfg->p_arrive + cfg->p_depart > 0) ? cfg->p_arrive / (cfg->p_arrive + cfg->p_depart) : 0;
        s->ports[p] = (cfg->mode == MODE_RANDOM) ? (rng_uniform(&s->rng[p]) < q) : 0;
    }
    s->cycle = -1;
    s->csv = csv;            /* opened and closed by main.c */
    return 0;
}

/* One OpenMP thread per charging port; each thread writes only its own element of the
 * shared array. The implicit barrier at the end of the parallel region guarantees the
 * MPI (master) thread then reads a consistent snapshot. */
void node_update_ports(NodeState *s, int cycle) {
    const Config *cfg = s->cfg;
    int k = cfg->k, node = s->node, mode = cfg->mode;
    int target_free = (mode == MODE_SCENARIO) ? scenario_free(node, cycle) : 0;
    int *ports = s->ports; uint64_t *rng = s->rng;
    double pa = cfg->p_arrive, pd = cfg->p_depart;

    #pragma omp parallel num_threads(k) default(none) shared(ports, rng, k, mode, target_free, pa, pd)
    {
        int p = omp_get_thread_num();
        if (p < k) {
            if (mode == MODE_SCENARIO) {
                ports[p] = (p >= target_free);          /* first target_free ports are free */
            } else {
                double u = rng_uniform(&rng[p]);
                if (ports[p]) { if (u < pd) ports[p] = 0; }   /* EV departs */
                else          { if (u < pa) ports[p] = 1; }   /* EV arrives */
            }
        }
    }
    int fr = 0;
    for (int p = 0; p < k; p++) if (!ports[p]) fr++;
    s->free_now = fr;
    s->cycle = cycle;
}

int node_congested(const NodeState *s, int free_ports) {
    return free_ports < s->cfg->threshold;
}

void inv_begin(NodeState *s, int cycle, double now) {
    s->inv_active = 1; s->inv_req_id = ++s->next_req_id; s->inv_cycle = cycle;
    s->inv_t_start = now; s->inv_replies = 0;
    s->inv_free_self = s->free_now;              /* snapshot: report fields all refer to this moment */
    fill_datetime(&s->inv_dt[0], &s->inv_dt[1], &s->inv_dt[2], &s->inv_dt[3], &s->inv_dt[4], &s->inv_dt[5]);
    char det[128];
    snprintf(det, sizeof(det), "free=%d detected %04d-%02d-%02d %02d:%02d:%02d; querying %d neighbours (req %d)",
             s->inv_free_self, s->inv_dt[0], s->inv_dt[1], s->inv_dt[2], s->inv_dt[3], s->inv_dt[4], s->inv_dt[5],
             s->n_nb, s->inv_req_id);
    log_event(s, "congestion_detected", cycle, det);
    s->inv_msgs_sent = s->inv_msgs_recv = s->inv_bytes_sent = s->inv_bytes_recv = 0;
    for (int d = 0; d < MAX_NB; d++) {
        s->inv_pending[d] = (s->nb[d] >= 0);
        s->inv_free[d] = -1; s->inv_status[d] = NB_UNKNOWN;
    }
}

int inv_record_reply(NodeState *s, const NbReply *r) {
    if (!s->inv_active || r->req_id != s->inv_req_id) return 0;   /* late reply: discarded */
    for (int d = 0; d < MAX_NB; d++) if (s->nb[d] == r->node && s->inv_pending[d]) {
        s->inv_pending[d] = 0; s->inv_free[d] = r->free_ports; s->inv_status[d] = NB_OK;
        s->inv_replies++; return 1;
    }
    return 0;
}

int inv_complete(const NodeState *s) {
    return s->inv_active && s->inv_replies == s->n_nb;
}

void inv_timeout(NodeState *s) {
    for (int d = 0; d < MAX_NB; d++) if (s->inv_pending[d]) {
        s->inv_pending[d] = 0; s->inv_status[d] = NB_UNKNOWN; s->inv_free[d] = -1;
        s->n_timeouts++;
        char det[64]; snprintf(det, sizeof(det), "neighbour %d marked UNKNOWN", s->nb[d]);
        log_event(s, "timeout", s->inv_cycle, det);
    }
    s->inv_replies = s->n_nb;   /* investigation can now be decided */
}

int inv_decide(NodeState *s) {
    int best = -1, best_free = -1;
    for (int d = 0; d < MAX_NB; d++) {
        if (s->nb[d] < 0 || s->inv_status[d] != NB_OK) continue;      /* UNKNOWN != available */
        int f = s->inv_free[d];
        if (f >= s->cfg->threshold &&
            (f > best_free || (f == best_free && s->nb[d] < best))) { best = s->nb[d]; best_free = f; }
    }
    s->inv_active = 0;
    if (best >= 0) {
        char det[96]; snprintf(det, sizeof(det), "redirect incoming EVs to neighbour %d (free=%d)", best, best_free);
        log_event(s, "local_redirect", s->inv_cycle, det);
        s->in_reported_incident = 0;
    }
    return best;
}

void inv_cancel(NodeState *s) {
    s->inv_active = 0;
    s->in_reported_incident = 0;
}

void build_report(NodeState *s, Report *r, double t_send) {
    memset(r, 0, sizeof(*r));
    r->report_id = ++s->next_report_id;
    r->node = s->node; r->row = s->row; r->col = s->col;
    r->cycle = s->inv_cycle;
    r->event_type = s->in_reported_incident ? EV_CONTINUING : EV_NEW;
    s->in_reported_incident = 1;
    r->free_ports = s->inv_free_self; r->k = s->cfg->k;      /* same snapshot as r->cycle */
    r->year = s->inv_dt[0]; r->month = s->inv_dt[1]; r->day = s->inv_dt[2];
    r->hour = s->inv_dt[3]; r->minute = s->inv_dt[4]; r->second = s->inv_dt[5];
    r->n_nb = s->n_nb;
    int j = 0;
    for (int d = 0; d < MAX_NB; d++) if (s->nb[d] >= 0) {
        r->nb_node[j] = s->nb[d]; r->nb_free[j] = s->inv_free[d]; r->nb_status[j] = s->inv_status[d]; j++;
    }
    for (; j < MAX_NB; j++) { r->nb_node[j] = -1; r->nb_free[j] = -1; r->nb_status[j] = NB_UNKNOWN; }
    r->inv_msgs_sent = s->inv_msgs_sent; r->inv_msgs_recv = s->inv_msgs_recv;
    r->inv_bytes_sent = s->inv_bytes_sent; r->inv_bytes_recv = s->inv_bytes_recv;
    r->cum_msgs = s->cum_msgs; r->cum_bytes = s->cum_bytes; r->timeout_count = s->n_timeouts;
    r->t_send = t_send;
    s->n_reports++;
}

void log_rtt(NodeState *s, const char *type, int peer, int cycle, int payload, double rtt_sec) {
    fprintf(s->csv, "rtt,%s,%d,%d,%d,%.3f,\n", type, peer, cycle, payload, rtt_sec * 1e6);
}
void log_event(NodeState *s, const char *what, int cycle, const char *detail) {
    fprintf(s->csv, "event,%s,,%d,,,%s\n", what, cycle, detail ? detail : "");
}
