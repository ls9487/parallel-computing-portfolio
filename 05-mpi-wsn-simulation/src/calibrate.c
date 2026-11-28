/*
 * FIT3143 Lab 3 - calibrate.c : per-message-type ping-pong before the simulation starts.
 * Uses the real payload/datatype and the real sender/receiver pairs, separate tags
 * (TAG_CAL_OFFSET + tag), and never touches simulation state or triggers termination.
 * Reported values are ROUND-TRIP times (proxy), not one-way latencies.
 *
 * Phase A: base <-> every node (sequential): REPORT, BASE_REPLY, TICK, TERMINATE, ACK.
 *          Each ping-pong is initiated by the side that sends that type in the real protocol
 *          (REPORT/TICK/ACK: node -> base -> node, timed by the node;
 *           BASE_REPLY/TERMINATE: base -> node -> base, timed by the base).
 * Phase B: neighbour pairs on cart_comm: NB_REQUEST, NB_REPLY, NB_DONE.
 *          4 sub-phases (dimension x parity) so that each node is in at most one pair at a time.
 */
#include "common.h"
#include <stdlib.h>
#include <string.h>

#define CAL_WARMUP 5

typedef struct { const char *name; int tag; MPI_Datatype dt; int count; int node_initiated; } CalType;

static void base_types(const MsgTypes *mt, CalType t[5]) {
    /* initiator = the side that sends this message type in the real protocol */
    t[0] = (CalType){"REPORT", TAG_REPORT, mt->report_t, 1, 1};
    t[1] = (CalType){"BASE_REPLY", TAG_BASE_REPLY, mt->breply_t, 1, 0};
    t[2] = (CalType){"TICK", TAG_TICK, MPI_INT, 1, 1};
    t[3] = (CalType){"TERMINATE", TAG_TERMINATE, MPI_INT, 1, 0};
    t[4] = (CalType){"ACK", TAG_ACK, MPI_INT, ACK_NINTS, 1};
}
static void nb_types(CalType t[3]) {
    t[0] = (CalType){"NB_REQUEST", TAG_NB_REQUEST, MPI_INT, 3, 1};
    t[1] = (CalType){"NB_REPLY", TAG_NB_REPLY, MPI_INT, 4, 1};
    t[2] = (CalType){"NB_DONE", TAG_NB_DONE, MPI_INT, 1, 1};
}

static void write_row(FILE *out, const char *name, int peer, int payload, double *v, int n) {
    double med, p95, mean;
    summarise(v, n, &med, &p95, &mean);
    fprintf(out, "calib,%s,%d,,%d,%.3f,initiated by real sender; round-trip; p95=%.3f;mean=%.3f;n=%d\n",
            name, peer, payload, med, p95, mean, n);
}

static void pingpong(MPI_Comm comm, int peer, const CalType *t, int iters, void *buf, double *samples) {
    for (int it = 0; it < CAL_WARMUP + iters; it++) {
        double ts = MPI_Wtime();
        MPI_Send(buf, t->count, t->dt, peer, TAG_CAL_OFFSET + t->tag, comm);
        MPI_Recv(buf, t->count, t->dt, peer, TAG_CAL_OFFSET + t->tag, comm, MPI_STATUS_IGNORE);
        if (it >= CAL_WARMUP) samples[it - CAL_WARMUP] = (MPI_Wtime() - ts) * 1e6;
    }
}
static void echo(MPI_Comm comm, int peer, const CalType *t, int iters, void *buf) {
    for (int it = 0; it < CAL_WARMUP + iters; it++) {
        MPI_Recv(buf, t->count, t->dt, peer, TAG_CAL_OFFSET + t->tag, comm, MPI_STATUS_IGNORE);
        MPI_Send(buf, t->count, t->dt, peer, TAG_CAL_OFFSET + t->tag, comm);
    }
}

static int payload_of(const CalType *t) { int s; MPI_Type_size(t->dt, &s); return s * t->count; }

void calibrate_base(const Config *cfg, const MsgTypes *mt, FILE *out) {
    CalType t[5]; base_types(mt, t);
    int N = cfg->rows * cfg->cols, iters = cfg->calib_iters;
    double *v = malloc(sizeof(double) * iters);
    Report buf; memset(&buf, 0, sizeof(buf));                 /* large enough for every type */
    if (!v) MPI_Abort(MPI_COMM_WORLD, 5);
    for (int j = 1; j <= N; j++)
        for (int k = 0; k < 5; k++) {
            if (t[k].node_initiated) { echo(MPI_COMM_WORLD, j, &t[k], iters, &buf); continue; }
            pingpong(MPI_COMM_WORLD, j, &t[k], iters, &buf, v);
            write_row(out, t[k].name, j - 1, payload_of(&t[k]), v, iters);
        }
    free(v);
    MPI_Barrier(MPI_COMM_WORLD);                              /* end of phase A */
    MPI_Barrier(MPI_COMM_WORLD);                              /* end of phase B */
}

void calibrate_node(const Config *cfg, const MsgTypes *mt, MPI_Comm cart, int node, FILE *out) {
    CalType tb[5]; base_types(mt, tb);
    CalType tn[3]; nb_types(tn);
    int iters = cfg->calib_iters;
    Report buf; memset(&buf, 0, sizeof(buf));
    double *v = malloc(sizeof(double) * iters);
    if (!v) MPI_Abort(MPI_COMM_WORLD, 5);

    /* phase A: node-initiated types are timed here; base-initiated types are echoed */
    for (int k = 0; k < 5; k++) {
        if (tb[k].node_initiated) {
            pingpong(MPI_COMM_WORLD, 0, &tb[k], iters, &buf, v);
            write_row(out, tb[k].name, -1, payload_of(&tb[k]), v, iters);
        } else echo(MPI_COMM_WORLD, 0, &tb[k], iters, &buf);
    }
    MPI_Barrier(MPI_COMM_WORLD);

    /* phase B: neighbour pairs */
    int coords[2]; MPI_Cart_coords(cart, node, 2, coords);
    for (int dim = 0; dim < 2; dim++)
        for (int parity = 0; parity < 2; parity++) {
            int src, dst; MPI_Cart_shift(cart, dim, 1, &src, &dst);
            int initiator = (coords[dim] % 2 == parity) && dst != MPI_PROC_NULL;
            int responder = (coords[dim] % 2 != parity) && src != MPI_PROC_NULL;
            for (int k = 0; k < 3; k++) {
                if (initiator) {
                    pingpong(cart, dst, &tn[k], iters, &buf, v);
                    write_row(out, tn[k].name, dst, payload_of(&tn[k]), v, iters);
                } else if (responder) {
                    echo(cart, src, &tn[k], iters, &buf);
                }
            }
            MPI_Barrier(cart);
        }
    free(v);
    MPI_Barrier(MPI_COMM_WORLD);
}
