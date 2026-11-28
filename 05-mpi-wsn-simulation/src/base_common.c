/*
 * FIT3143 Lab 3 - base_common.c : Task 2 shared logic.
 *   - validity table driven only by the base station's own MPI_Wtime receive times
 *   - candidate search (second ring, conservative exclusion, Manhattan, all ties)
 *   - TERMINATE / ACK accounting, logging (events log, reports CSV, summary CSV)
 */
#define _POSIX_C_SOURCE 200809L
#include "base_common.h"
#include <stdlib.h>
#include <string.h>

static double now_b(const BaseState *b) { return MPI_Wtime() - b->t0; }
static int valid(const BaseState *b, double t, double now) { return t >= 0 && now - t <= b->W; }

int base_init(BaseState *b, const Config *cfg, const MsgTypes *mt, double t0, FILE *rtt) {
    memset(b, 0, sizeof(*b));
    b->cfg = cfg; b->mt = mt; b->N = cfg->rows * cfg->cols; b->t0 = t0;
    b->W = validity_real_sec(cfg); b->rtt = rtt;
    int N = b->N;
    b->last_self = malloc(sizeof(double) * N);
    b->cong_evid = malloc(sizeof(double) * N);
    b->reports_from = calloc(N, sizeof(int));
    b->acks = calloc(N, sizeof(AckMsg));
    b->got_ack = calloc(N, sizeof(int));
    b->term_rtt_us = calloc(N, sizeof(double));
    if (!b->last_self || !b->cong_evid || !b->reports_from || !b->acks || !b->got_ack || !b->term_rtt_us) {
        fprintf(stderr, "base: allocation failed\n"); return -1;
    }
    for (int i = 0; i < N; i++) { b->last_self[i] = -1; b->cong_evid[i] = -1; }
    if (pool_init(&b->pool, 4 * N + 16) != 0) return -1;
    b->events = open_out(cfg, "base_events.log");
    b->reports = open_out(cfg, "base_reports.csv");
    if (!b->events || !b->reports) return -1;
    fprintf(b->events, "# base station %s, grid %dx%d, validity %.1f sim s = %.3f real s\n",
            base_version_name(), cfg->rows, cfg->cols, cfg->validity_sim_sec, b->W);
    fprintf(b->reports,
        "base_time_s,report_id,node,row,col,cycle,event,free_ports,datetime,n_nb,neighbours,"
        "inv_msgs_sent,inv_msgs_recv,inv_bytes_sent,inv_bytes_recv,cum_msgs,cum_bytes,timeouts,"
        "valid_nb_reports,status,candidates,compute_us\n");
    return 0;
}

static void send_terminate_all(BaseState *b) {
    b->terminating = 1; b->t_term = MPI_Wtime();
    for (int i = 0; i < b->N; i++) {
        SendSlot *sl = pool_get(&b->pool); sl->buf.i = 0;
        MPI_Isend(&sl->buf.i, 1, MPI_INT, i + 1, TAG_TERMINATE, MPI_COMM_WORLD, &sl->req);
        b->msgs_out++; b->payload_out += b->mt->sz_int;
    }
    fprintf(b->events, "[%.3f] simulation time reached (planned %.3f s): TERMINATE sent to %d nodes\n",
            now_b(b), b->cfg->cycles * b->cfg->period_sec, b->N);
}

/* end condition is only checked when the base is woken by a TICK or a report (same in B1/B2/B3) */
static void check_end(BaseState *b) {
    if (!b->terminating && now_b(b) >= b->cfg->cycles * b->cfg->period_sec) send_terminate_all(b);
}

void base_on_report(BaseState *b, const Report *r) {
    const Config *cfg = b->cfg;
    double t_c0 = MPI_Wtime();
    double now = now_b(b);
    int R = r->node;
    b->msgs_in++; b->payload_in += b->mt->sz_report;
    b->n_reports++; b->reports_from[R]++;
    if (r->event_type == EV_NEW) b->n_new++; else b->n_cont++;

    /* update evidence: R congested; neighbours listed as congested (status OK and free < threshold) */
    b->last_self[R] = now; b->cong_evid[R] = now;
    for (int j = 0; j < r->n_nb; j++)
        if (r->nb_status[j] == NB_OK && r->nb_free[j] < cfg->threshold) b->cong_evid[r->nb_node[j]] = now;

    /* candidate search */
    int nbR[MAX_NB]; node_neighbours(cfg, R, nbR);
    int *mark = calloc(b->N, sizeof(int));
    int cand[64], nc = 0;
    char validbuf[128]; int voff = 0; validbuf[0] = '\0';
    for (int d = 0; d < MAX_NB; d++) {
        int n = nbR[d]; if (n < 0) continue;
        if (valid(b, b->last_self[n], now)) {           /* n's own report still valid -> no route via n */
            voff += snprintf(validbuf + voff, sizeof(validbuf) - voff, "%s%d", voff ? ";" : "", n);
            continue;
        }
        int nbn[MAX_NB]; node_neighbours(cfg, n, nbn);
        for (int e = 0; e < MAX_NB; e++) {
            int x = nbn[e]; if (x < 0 || x == R) continue;
            int isNR = 0; for (int q = 0; q < MAX_NB; q++) if (nbR[q] == x) isNR = 1;
            if (isNR) continue;
            if (valid(b, b->cong_evid[x], now)) continue;   /* conservative exclusion */
            if (mark && !mark[x]) { mark[x] = 1; if (nc < 64) cand[nc++] = x; }
        }
    }
    free(mark);

    BaseReply br; memset(&br, 0, sizeof(br));
    br.report_id = r->report_id; br.t_echo = r->t_send;
    if (nc == 0) { br.status = REPLY_NONE_NEARBY; b->n_none_replies++; }
    else {
        int best = 1 << 30;
        for (int i = 0; i < nc; i++) { int dd = manhattan(cfg, R, cand[i]); if (dd < best) best = dd; }
        /* all equally nearest candidates, ascending node id */
        for (int x = 0; x < b->N && br.n_cand < MAX_CAND; x++)
            for (int i = 0; i < nc; i++) if (cand[i] == x && manhattan(cfg, R, x) == best) br.cand[br.n_cand++] = x;
        br.status = REPLY_CANDIDATES; b->n_cand_replies++;
    }
    double compute_us = (MPI_Wtime() - t_c0) * 1e6;
    b->compute_us_sum += compute_us;

    SendSlot *sl = pool_get(&b->pool); sl->buf.br = br;
    MPI_Isend(&sl->buf.br, 1, b->mt->breply_t, R + 1, TAG_BASE_REPLY, MPI_COMM_WORLD, &sl->req);
    b->msgs_out++; b->payload_out += b->mt->sz_breply;

    /* logging: base_time_s is written with %.17g (exact double round-trip) so that the offline
     * checker reproduces validity decisions exactly, even at the window boundary */
    char nbs[128]; int off = 0; nbs[0] = '\0';
    for (int j = 0; j < r->n_nb; j++)
        off += snprintf(nbs + off, sizeof(nbs) - off, "%s%d:%d:%s", j ? "|" : "", r->nb_node[j], r->nb_free[j],
                        r->nb_status[j] == NB_OK ? "OK" : "UNKNOWN");
    char cands[64]; int co = 0; cands[0] = '\0';
    for (int i = 0; i < br.n_cand; i++) co += snprintf(cands + co, sizeof(cands) - co, "%s%d", i ? ";" : "", br.cand[i]);
    fprintf(b->reports, "%.17g,%d,%d,%d,%d,%d,%s,%d,%04d-%02d-%02d %02d:%02d:%02d,%d,%s,%d,%d,%d,%d,%d,%d,%d,%s,%s,%s,%.3f\n",
        now, r->report_id, R, r->row, r->col, r->cycle, r->event_type == EV_NEW ? "NEW" : "CONTINUING",
        r->free_ports, r->year, r->month, r->day, r->hour, r->minute, r->second, r->n_nb, nbs,
        r->inv_msgs_sent, r->inv_msgs_recv, r->inv_bytes_sent, r->inv_bytes_recv, r->cum_msgs, r->cum_bytes,
        r->timeout_count, validbuf, br.status == REPLY_NONE_NEARBY ? "NONE_NEARBY" : "CANDIDATES", cands, compute_us);
    fprintf(b->events, "[%.3f] REPORT %d from node %d (%d,%d) cycle %d %s free=%d nb=[%s] -> %s %s\n",
        now, r->report_id, R, r->row, r->col, r->cycle, r->event_type == EV_NEW ? "NEW" : "CONTINUING",
        r->free_ports, nbs, br.status == REPLY_NONE_NEARBY ? "no nodes available nearby" : "candidates", cands);

    check_end(b);
}

void base_on_tick(BaseState *b, int cycle) {
    (void)cycle;
    b->ticks_recv++; b->msgs_in++; b->payload_in += b->mt->sz_int;
    check_end(b);
}

void base_on_ack(BaseState *b, const AckMsg *a, int src_world) {
    int i = src_world - 1;
    if (i < 0 || i >= b->N || b->got_ack[i]) { fprintf(stderr, "base: unexpected ACK from %d\n", src_world); return; }
    b->got_ack[i] = 1; b->acks[i] = *a; b->n_acks++;
    b->msgs_in++; b->payload_in += b->mt->sz_ack;
    b->term_rtt_us[i] = (MPI_Wtime() - b->t_term) * 1e6;
    fprintf(b->rtt, "rtt,TERMINATE_ACK,%d,,%d,%.3f,includes draining\n", i, b->mt->sz_int + b->mt->sz_ack, b->term_rtt_us[i]);
    fprintf(b->events, "[%.3f] ACK from node %d (reports=%d ticks=%d timeouts=%d)\n",
            now_b(b), i, a->n_reports, a->n_ticks, a->n_timeouts);
}

/* finished only when every node ACKed AND every report/TICK each node says it sent has been received */
int base_finished(BaseState *b) {
    if (!b->terminating || b->n_acks < b->N) return 0;
    for (int i = 0; i < b->N; i++) if (b->reports_from[i] != b->acks[i].n_reports) return 0;
    if (b->ticks_recv != b->acks[0].n_ticks) return 0;
    b->t_finish = MPI_Wtime();
    return 1;
}

void base_close(BaseState *b) {
    const Config *cfg = b->cfg;
    pool_waitall(&b->pool);
    long node_msgs = 0, node_bytes = 0; int timeouts = 0, nbreq = 0;
    for (int i = 0; i < b->N; i++) {
        node_msgs += b->acks[i].cum_msgs; node_bytes += b->acks[i].cum_bytes;
        timeouts += b->acks[i].n_timeouts; nbreq += b->acks[i].n_nb_requests;
    }
    double *tmp = malloc(sizeof(double) * (b->N > 0 ? b->N : 1));
    double med = 0, p95 = 0, mean = 0;
    if (tmp) { memcpy(tmp, b->term_rtt_us, sizeof(double) * b->N); summarise(tmp, b->N, &med, &p95, &mean); free(tmp); }

    fprintf(b->events, "[%.3f] all %d ACKs received; finished. alerts(NEW)=%d reports=%d\n",
            b->t_finish - b->t0, b->n_acks, b->n_new, b->n_reports);
    fprintf(b->events, "send pool: capacity=%d peak_in_flight=%d waits_for_free_slot=%ld\n",
            b->pool.n, b->pool.peak, b->pool.waits);
    FILE *sum = open_out(cfg, "base_summary.csv");
    if (sum) {
        fprintf(sum, "label,node_version,base_version,rows,cols,nodes,k,threshold,mode,seed,p_arrive,p_depart,"
            "cycles,period_sec,sim_sec_per_cycle,validity_sim_sec,timeout_sec,planned_sim_time_s,"
            "terminate_sent_s,finished_s,alerts_new,reports_total,reports_continuing,replies_candidates,"
            "replies_none_nearby,ticks,acks,base_msgs_in,base_msgs_out,base_payload_in,base_payload_out,"
            "node_nb_msgs_total,node_nb_payload_total,nb_requests_total,timeouts_total,mean_compute_us,"
            "term_ack_median_us,term_ack_p95_us,poll_us\n");
        fprintf(sum, "%s,%s,%s,%d,%d,%d,%d,%d,%s,%llu,%.3f,%.3f,%d,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,"
            "%d,%d,%d,%d,%d,%d,%d,%d,%d,%ld,%ld,%ld,%ld,%d,%d,%.3f,%.3f,%.3f,%d\n",
            cfg->label, node_version_name(), base_version_name(), cfg->rows, cfg->cols, b->N, cfg->k, cfg->threshold,
            cfg->mode == MODE_RANDOM ? "random" : "scenario", (unsigned long long)cfg->seed, cfg->p_arrive, cfg->p_depart,
            cfg->cycles, cfg->period_sec, cfg->sim_sec_per_cycle, cfg->validity_sim_sec, cfg->timeout_sec,
            cfg->cycles * cfg->period_sec, b->t_term - b->t0, b->t_finish - b->t0,
            b->n_new, b->n_reports, b->n_cont, b->n_cand_replies, b->n_none_replies, b->ticks_recv, b->n_acks,
            b->msgs_in, b->msgs_out, b->payload_in, b->payload_out, node_msgs, node_bytes, nbreq, timeouts,
            b->n_reports ? b->compute_us_sum / b->n_reports : 0.0, med, p95, cfg->poll_us);
        fclose(sum);
    }
    printf("[base %s+%s] %dx%d: alerts(NEW)=%d reports=%d candidates=%d none=%d ticks=%d acks=%d timeouts=%d "
           "terminate@%.2fs finished@%.2fs\n",
           node_version_name(), base_version_name(), cfg->rows, cfg->cols, b->n_new, b->n_reports,
           b->n_cand_replies, b->n_none_replies, b->ticks_recv, b->n_acks, timeouts,
           b->t_term - b->t0, b->t_finish - b->t0);
    fclose(b->events); fclose(b->reports);
    pool_free(&b->pool);
    free(b->last_self); free(b->cong_evid); free(b->reports_from);
    free(b->acks); free(b->got_ack); free(b->term_rtt_us);
}
