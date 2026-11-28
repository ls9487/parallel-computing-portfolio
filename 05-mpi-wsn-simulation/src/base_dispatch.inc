/* shared receive-dispatch used by B1 and B2 after a probe told us the tag/source */
static void recv_and_dispatch(BaseState *b, const MPI_Status *st) {
    const MsgTypes *mt = b->mt;
    if (st->MPI_TAG == TAG_REPORT) {
        Report r; MPI_Recv(&r, 1, mt->report_t, st->MPI_SOURCE, TAG_REPORT, MPI_COMM_WORLD, MPI_STATUS_IGNORE);
        base_on_report(b, &r);
    } else if (st->MPI_TAG == TAG_TICK) {
        int c; MPI_Recv(&c, 1, MPI_INT, st->MPI_SOURCE, TAG_TICK, MPI_COMM_WORLD, MPI_STATUS_IGNORE);
        base_on_tick(b, c);
    } else if (st->MPI_TAG == TAG_ACK) {
        AckMsg a; MPI_Recv(&a, ACK_NINTS, MPI_INT, st->MPI_SOURCE, TAG_ACK, MPI_COMM_WORLD, MPI_STATUS_IGNORE);
        base_on_ack(b, &a, st->MPI_SOURCE);
    } else {
        fprintf(stderr, "base: unexpected tag %d from %d\n", st->MPI_TAG, st->MPI_SOURCE);
        MPI_Abort(MPI_COMM_WORLD, 3);
    }
}
