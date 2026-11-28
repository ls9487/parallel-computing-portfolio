/*
 * FIT3143 Lab 3 - Task 2, version B3 (pre-posted MPI_Irecv + MPI_Testany).
 * Single MPI process, single thread. Pre-posts one MPI_Irecv per (node, REPORT), one per (node, ACK)
 * and one for TICK (from Node 0), each with its own correctly typed buffer, then completes them
 * with MPI_Testany and re-posts. Reports are guaranteed to be handled before that node's ACK because
 * a node only ACKs after receiving the reply to its last report; TICK completeness is checked
 * with the TICK count carried in Node 0's ACK. Remaining pre-posted receives are cancelled at the end.
 */
#include "base_common.h"
#include <stdlib.h>
const char *base_version_name(void) { return "B3"; }

int run_base(const Config *cfg, const MsgTypes *mt, double t0, FILE *rtt) {
    BaseState b;
    if (base_init(&b, cfg, mt, t0, rtt) != 0) return -1;
    int N = b.N, nreq = 2 * N + 1;
    MPI_Request *req = malloc(sizeof(MPI_Request) * nreq);
    Report *rbuf = malloc(sizeof(Report) * N);
    AckMsg *abuf = malloc(sizeof(AckMsg) * N);
    int tickbuf = 0;
    if (!req || !rbuf || !abuf) { fprintf(stderr, "base: allocation failed\n"); MPI_Abort(MPI_COMM_WORLD, 4); }
    for (int i = 0; i < N; i++) {
        MPI_Irecv(&rbuf[i], 1, mt->report_t, i + 1, TAG_REPORT, MPI_COMM_WORLD, &req[i]);
        MPI_Irecv(&abuf[i], ACK_NINTS, MPI_INT, i + 1, TAG_ACK, MPI_COMM_WORLD, &req[N + i]);
    }
    MPI_Irecv(&tickbuf, 1, MPI_INT, 1, TAG_TICK, MPI_COMM_WORLD, &req[2 * N]);

    while (!base_finished(&b)) {
        int idx, flag = 0; MPI_Status st;
        MPI_Testany(nreq, req, &idx, &flag, &st);
        if (!flag || idx == MPI_UNDEFINED) { poll_idle(); continue; }
        if (idx < N) {
            base_on_report(&b, &rbuf[idx]);
            MPI_Irecv(&rbuf[idx], 1, mt->report_t, idx + 1, TAG_REPORT, MPI_COMM_WORLD, &req[idx]);
        } else if (idx < 2 * N) {
            base_on_ack(&b, &abuf[idx - N], idx - N + 1);      /* one ACK per node: not re-posted */
        } else {
            base_on_tick(&b, tickbuf);
            MPI_Irecv(&tickbuf, 1, MPI_INT, 1, TAG_TICK, MPI_COMM_WORLD, &req[2 * N]);
        }
    }
    /* cancel receives that can no longer match anything */
    for (int i = 0; i < nreq; i++) if (req[i] != MPI_REQUEST_NULL) {
        MPI_Cancel(&req[i]); MPI_Wait(&req[i], MPI_STATUS_IGNORE);
    }
    free(req); free(rbuf); free(abuf);
    base_close(&b);
    return 0;
}
