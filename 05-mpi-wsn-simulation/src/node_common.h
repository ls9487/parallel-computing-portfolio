/*
 * FIT3143 Lab 3 - node_common.h : Task 1 logic shared by N1 (blocking) and N2 (non-blocking).
 * Communication mechanics live in node_n1_blocking.c / node_n2_nonblocking.c.
 */
#ifndef LAB3_NODE_COMMON_H
#define LAB3_NODE_COMMON_H
#include "common.h"

typedef struct {
    const Config   *cfg;
    const MsgTypes *mt;
    MPI_Comm cart;
    int node, row, col;
    int nb[MAX_NB], n_nb;              /* neighbour node ids (= cart ranks), -1 if none */

    /* shared array updated by k OpenMP threads (1 = occupied, 0 = free) */
    int      ports[MAX_PORTS];
    uint64_t rng[MAX_PORTS];
    int      free_now;                 /* snapshot read by the MPI thread after the parallel region */
    int      cycle;                    /* last completed cycle index */

    /* current congestion investigation */
    int    inv_active, inv_req_id, inv_cycle, inv_replies;
    int    inv_free_self;               /* own free ports when the congestion was discovered */
    int    inv_dt[6];                   /* date/time when the congestion was discovered */
    double inv_t_start;
    int    inv_pending[MAX_NB];        /* 1 = waiting for this neighbour's reply */
    int    inv_free[MAX_NB], inv_status[MAX_NB];
    int    inv_msgs_sent, inv_msgs_recv, inv_bytes_sent, inv_bytes_recv;
    int    next_req_id;

    int    outstanding_replies;        /* requests sent whose reply has not arrived (incl. timed out) */
    int    awaiting_base;              /* report sent, BASE_REPLY not yet received */
    int    in_reported_incident;       /* for NEW / CONTINUING classification */
    int    next_report_id;

    /* counters (also sent in ACK) */
    int cum_msgs, cum_bytes;           /* neighbour messages sent + received, MPI payload bytes */
    int n_reports, n_timeouts, n_ticks, n_nb_requests;

    FILE *csv;                         /* <label>_node_<id>.csv */
} NodeState;

int  node_state_init(NodeState *s, const Config *cfg, const MsgTypes *mt, MPI_Comm cart, int node, FILE *csv);

void node_update_ports(NodeState *s, int cycle);      /* OpenMP: one thread per port */
int  node_congested(const NodeState *s, int free_ports);
int  scenario_reply_delay_active(const NodeState *s); /* scenario 6 (N2 only) */
double scenario_reply_delay_sec(void);

/* investigation bookkeeping (no MPI calls) */
void inv_begin(NodeState *s, int cycle, double now);
int  inv_record_reply(NodeState *s, const NbReply *r);   /* returns 1 if it belonged to the current investigation */
int  inv_complete(const NodeState *s);
void inv_timeout(NodeState *s);
/* decides after the investigation: returns neighbour id for local redirect, or -1 => report to base */
int  inv_decide(NodeState *s);
void inv_cancel(NodeState *s);                       /* end investigation without redirect/report */
void build_report(NodeState *s, Report *r, double t_send);

void log_rtt(NodeState *s, const char *type, int peer, int cycle, int payload, double rtt_sec);
void log_event(NodeState *s, const char *what, int cycle, const char *detail);

#endif
