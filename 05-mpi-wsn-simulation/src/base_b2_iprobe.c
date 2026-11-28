/*
 * FIT3143 Lab 3 - Task 2, version B2 (MPI_Iprobe polling).
 * Single MPI process, single thread. Periodically polls with MPI_Iprobe(MPI_ANY_SOURCE, MPI_ANY_TAG);
 * sleeps briefly when nothing is pending. End condition checked on TICK/report (same as B1/B3).
 */
#include "base_common.h"
const char *base_version_name(void) { return "B2"; }
#include "base_dispatch.inc"

int run_base(const Config *cfg, const MsgTypes *mt, double t0, FILE *rtt) {
    BaseState b;
    if (base_init(&b, cfg, mt, t0, rtt) != 0) return -1;
    while (!base_finished(&b)) {
        MPI_Status st; int flag = 0;
        MPI_Iprobe(MPI_ANY_SOURCE, MPI_ANY_TAG, MPI_COMM_WORLD, &flag, &st);
        if (flag) recv_and_dispatch(&b, &st);
        else poll_idle();
    }
    base_close(&b);
    return 0;
}
