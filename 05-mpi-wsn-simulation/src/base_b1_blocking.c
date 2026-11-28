/*
 * FIT3143 Lab 3 - Task 2, version B1 (blocking receive).
 * Single MPI process, single thread. Blocks in MPI_Probe(MPI_ANY_SOURCE, MPI_ANY_TAG) and then
 * receives the message with the matching datatype (MPI_Recv). It cannot check the clock while
 * blocked, so it relies on the periodic TICK from Node 0 to wake up and test the end condition.
 * Replies / TERMINATE are sent with MPI_Isend (identical in B1/B2/B3: only the receive side differs).
 */
#include "base_common.h"
const char *base_version_name(void) { return "B1"; }
#include "base_dispatch.inc"

int run_base(const Config *cfg, const MsgTypes *mt, double t0, FILE *rtt) {
    BaseState b;
    if (base_init(&b, cfg, mt, t0, rtt) != 0) return -1;
    while (!base_finished(&b)) {
        MPI_Status st;
        MPI_Probe(MPI_ANY_SOURCE, MPI_ANY_TAG, MPI_COMM_WORLD, &st);   /* blocks */
        recv_and_dispatch(&b, &st);
    }
    base_close(&b);
    return 0;
}
