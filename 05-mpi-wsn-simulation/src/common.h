/*
 * FIT3143 Lab 3 - EV charging WSN simulation
 * common.h : shared configuration, message formats, tags, helpers.
 *
 * Rank mapping (fixed):
 *   World rank 0          = Base Station
 *   World rank i+1        = EV charging Node i = Cartesian rank i
 *   Node i coordinates    = (i / cols, i % cols)   (row-major, reorder = 0)
 *
 * Communicators:
 *   cart_comm       : node <-> neighbour messages only
 *   MPI_COMM_WORLD  : node <-> base station messages only
 */
#ifndef LAB3_COMMON_H
#define LAB3_COMMON_H

#include <mpi.h>
#include <stdio.h>
#include <stdint.h>

/* ---------------- tags ---------------- */
#define TAG_NB_REQUEST   10
#define TAG_NB_REPLY     11
#define TAG_NB_DONE      12
#define TAG_REPORT       20
#define TAG_BASE_REPLY   21
#define TAG_TICK         22
#define TAG_TERMINATE    23
#define TAG_ACK          24
#define TAG_CAL_OFFSET   70      /* calibration tag = TAG_CAL_OFFSET + message tag */

/* ---------------- limits ---------------- */
#define MAX_PORTS        64
#define MAX_NB           4
#define MAX_CAND         8
#define POLL_SLEEP_US_DEFAULT 200  /* default sleep inside polling loops (-P); 0 = busy-poll, no sleep */

/* neighbour order used everywhere: up, down, left, right */
#define DIR_UP    0
#define DIR_DOWN  1
#define DIR_LEFT  2
#define DIR_RIGHT 3

/* neighbour entry status inside a report */
#define NB_OK       0
#define NB_UNKNOWN  1            /* reply timed out (N2 only) */

/* report event type */
#define EV_NEW         0
#define EV_CONTINUING  1

/* base reply status */
#define REPLY_CANDIDATES   0
#define REPLY_NONE_NEARBY  1

/* port update mode */
#define MODE_RANDOM    0
#define MODE_SCENARIO  1

/* ---------------- configuration ---------------- */
typedef struct {
    int    rows, cols;           /* m x n grid */
    int    cycles;               /* simulation cycles before base terminates */
    double period_sec;           /* real seconds per cycle */
    double sim_sec_per_cycle;    /* simulated seconds represented by one cycle */
    double validity_sim_sec;     /* report validity window (simulated seconds) */
    int    k;                    /* charging ports per node (= OpenMP threads) */
    int    threshold;            /* congested if free_ports < threshold */
    int    mode;                 /* MODE_RANDOM / MODE_SCENARIO */
    uint64_t seed;
    double p_arrive, p_depart;   /* random mode per-port transition probabilities */
    double timeout_sec;          /* neighbour reply timeout (N2 only) */
    int    calib_iters;          /* ping-pong iterations per message type */
    int    poll_us;              /* sleep (us) when a polling loop finds nothing; 0 = no sleep */
    char   outdir[256];
    char   label[128];
} Config;

/* ---------------- message payloads ---------------- */
typedef struct { int req_id, src_node, cycle; } NbRequest;                 /* 3 MPI_INT */
typedef struct { int req_id, node, free_ports, cycle; } NbReply;           /* 4 MPI_INT */

#define REPORT_NINTS 35
typedef struct {
    int report_id, node, row, col, cycle, event_type, free_ports, k;       /* 8  */
    int year, month, day, hour, minute, second;                             /* 6  */
    int n_nb;                                                               /* 1  */
    int nb_node[MAX_NB], nb_free[MAX_NB], nb_status[MAX_NB];                /* 12 */
    int inv_msgs_sent, inv_msgs_recv, inv_bytes_sent, inv_bytes_recv;       /* 4  */
    int cum_msgs, cum_bytes, timeout_count;                                 /* 3  */
    int pad_;                                                               /* 1 (keeps double aligned) */
    double t_send;               /* sender-local MPI_Wtime, echoed back for RTT */
} Report;

#define BREPLY_NINTS 12
typedef struct {
    int report_id, status, n_cand;                                          /* 3 */
    int cand[MAX_CAND];                                                     /* 8 */
    int pad_;                                                               /* 1 */
    double t_echo;               /* = Report.t_send */
} BaseReply;

#define ACK_NINTS 7
typedef struct {
    int node, cum_msgs, cum_bytes, n_reports, n_timeouts, n_ticks, n_nb_requests;
} AckMsg;

/* ---------------- shared state ---------------- */
typedef struct {
    MPI_Datatype report_t;       /* derived struct datatype for Report */
    MPI_Datatype breply_t;       /* derived struct datatype for BaseReply */
    int sz_report, sz_breply;    /* MPI payload sizes (MPI_Type_size) */
    int sz_nbreq, sz_nbrep, sz_int, sz_ack;
} MsgTypes;

/* ---------------- helpers (common.c) ---------------- */
int    parse_args(int argc, char **argv, Config *cfg, int rank);
void   create_msg_types(MsgTypes *mt);
void   free_msg_types(MsgTypes *mt);
double validity_real_sec(const Config *cfg);
uint64_t splitmix64(uint64_t *state);
uint64_t mix_seed(uint64_t seed, int node, int port);
double rng_uniform(uint64_t *state);
int    node_neighbours(const Config *cfg, int node, int nb[MAX_NB]);  /* -1 if none */
int    manhattan(const Config *cfg, int a, int b);
void   fill_datetime(int *y, int *mo, int *d, int *h, int *mi, int *s);
FILE  *open_out(const Config *cfg, const char *suffix);
void   sleep_us(long us);
void   poll_idle(void);           /* polling-loop idle step: sleeps g_poll_us, or nothing if 0 */
extern int g_poll_us;
void   log_resources(FILE *f, int rank, double t_start_wall, double cpu_start); /* host + CPU time rows */
double cpu_seconds(void);          /* process CPU time (user+sys, all threads) */
int    cmp_double(const void *a, const void *b);
void   summarise(double *v, int n, double *median, double *p95, double *mean);


/* ---------------- non-blocking send pool (N2 and base station) ---------------- */
typedef union { NbRequest a; NbReply b; Report r; BaseReply br; AckMsg ack; int i; } MsgBuf;
typedef struct { MPI_Request req; int used; MsgBuf buf; } SendSlot;
typedef struct { SendSlot *s; int n; int peak; long waits; } SendPool;   /* peak in-flight, times a free slot had to be waited for */
int       pool_init(SendPool *p, int n);
SendSlot *pool_get(SendPool *p);          /* free slot; waits for one if all busy */
int       pool_busy(SendPool *p);         /* tests in-flight sends, returns count still busy */
void      pool_waitall(SendPool *p);
void      pool_free(SendPool *p);

/* ---------------- version entry points ---------------- */
/* Task 1 (node_n1_blocking.c or node_n2_nonblocking.c) */
int run_node(const Config *cfg, const MsgTypes *mt, MPI_Comm cart_comm, int node, double t0, FILE *csv);
const char *node_version_name(void);
/* Task 2 (base_b1/b2/b3) */
int run_base(const Config *cfg, const MsgTypes *mt, double t0, FILE *rtt_csv);
const char *base_version_name(void);

/* calibration (calibrate.c) */
void calibrate_base(const Config *cfg, const MsgTypes *mt, FILE *out);
void calibrate_node(const Config *cfg, const MsgTypes *mt, MPI_Comm cart_comm, int node, FILE *out);

#endif
