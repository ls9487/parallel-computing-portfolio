/*
 * FIT3143 Lab 3 - base_common.h : Task 2 logic shared by B1/B2/B3.
 * Only the receive mechanism differs between versions (see base_b*.c).
 */
#ifndef LAB3_BASE_COMMON_H
#define LAB3_BASE_COMMON_H
#include "common.h"

typedef struct {
    const Config *cfg; const MsgTypes *mt;
    int N;                       /* number of charging nodes */
    double t0, W;                /* simulation start (base clock), validity window in real seconds */
    double *last_self;           /* base receive time of node's own latest report (<0 = none) */
    double *cong_evid;           /* latest base time any report showed the node congested */
    int    *reports_from;        /* reports received per node */
    AckMsg *acks; int *got_ack;
    double *term_rtt_us;         /* TERMINATE -> ACK per node */
    int n_acks, ticks_recv;
    int n_reports, n_new, n_cont, n_cand_replies, n_none_replies;
    double compute_us_sum;
    long  payload_in, payload_out;
    int   msgs_in, msgs_out;
    int terminating; double t_term, t_finish;
    SendPool pool;
    FILE *events, *reports, *rtt;
} BaseState;

int  base_init(BaseState *b, const Config *cfg, const MsgTypes *mt, double t0, FILE *rtt);
void base_on_report(BaseState *b, const Report *r);
void base_on_tick(BaseState *b, int cycle);
void base_on_ack(BaseState *b, const AckMsg *a, int src_world);
int  base_finished(BaseState *b);
void base_close(BaseState *b);

#endif
