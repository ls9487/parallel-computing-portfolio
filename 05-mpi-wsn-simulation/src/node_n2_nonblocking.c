/*
 * FIT3143 Lab 3 - Task 1, version N2 (non-blocking).
 *
 * Event loop on the MPI (master) thread:
 *   - outgoing messages: MPI_Isend from a bounded send pool (never waits for the receiver)
 *   - incoming messages: MPI_Iprobe (MPI_ANY_SOURCE, MPI_ANY_TAG) then the matching MPI_Recv
 *     (the message has already arrived, so the receive completes immediately)
 *   - while waiting for neighbour replies or the base-station reply, the node keeps
 *     running its cycles, serving neighbour requests and handling TERMINATE.
 *   - neighbour reply timeout (cfg->timeout_sec): missing neighbours become UNKNOWN.
 *   - report fields use the snapshot taken when the congestion was discovered (inv_begin);
 *     if the node has recovered by the time the investigation completes, the report is cancelled.
 *
 * Shutdown: TERMINATE -> STOPPING (no new requests) -> DONE to every neighbour ->
 *   DRAINING -> ACK only when: all neighbour DONEs received, every reply to our own
 *   requests received (even late ones), no held/unsent replies, base reply received,
 *   and all non-blocking sends completed.
 */
#define _POSIX_C_SOURCE 200809L
#include "node_common.h"
#include <stdlib.h>
#include <string.h>

const char *node_version_name(void) { return "N2"; }

enum { ST_RUN, ST_STOPPING, ST_DRAINING, ST_FINISHED };

typedef struct { NbRequest req; int from; double release; } Held;
#define MAX_HELD 32
#define MSG_BUDGET 32      /* max messages handled per source per loop pass */

static void send_cart(NodeState *s, SendPool *pool, const void *msg, int count, int tag, int dest, int bytes) {
    SendSlot *sl = pool_get(pool);
    memcpy(&sl->buf, msg, (size_t)bytes);
    MPI_Isend(&sl->buf, count, MPI_INT, dest, tag, s->cart, &sl->req);
    s->cum_msgs++; s->cum_bytes += bytes;
}

static void reply_to(NodeState *s, SendPool *pool, const NbRequest *rq, int from) {
    NbReply rp = { rq->req_id, s->node, s->free_now, s->cycle };
    send_cart(s, pool, &rp, 4, TAG_NB_REPLY, from, s->mt->sz_nbrep);
}

int run_node(const Config *cfg, const MsgTypes *mt, MPI_Comm cart, int node, double t0, FILE *csv) {
    NodeState s;
    if (node_state_init(&s, cfg, mt, cart, node, csv) != 0) return -1;
    SendPool pool;
    if (pool_init(&pool, 64) != 0) return -1;
    Held held[MAX_HELD]; int nheld = 0;

    int state = ST_RUN, next_cycle = 0, done_recv = 0;
    MPI_Status st;

    while (state != ST_FINISHED) {
        double now = MPI_Wtime();
        int busy = 0;

        /* ---- 1. start of a new cycle ---- */
        if (state == ST_RUN && now >= t0 + next_cycle * cfg->period_sec) {
            node_update_ports(&s, next_cycle);
            if (node == 0) {                                   /* wake-up TICK for the base station */
                SendSlot *sl = pool_get(&pool); sl->buf.i = next_cycle;
                MPI_Isend(&sl->buf.i, 1, MPI_INT, 0, TAG_TICK, MPI_COMM_WORLD, &sl->req);
                s.n_ticks++;
            }
            if (node_congested(&s, s.free_now)) {
                if (!s.inv_active && !s.awaiting_base) {       /* at most one investigation */
                    inv_begin(&s, next_cycle, now);
                    for (int d = 0; d < MAX_NB; d++) if (s.nb[d] >= 0) {
                        NbRequest rq = { s.inv_req_id, node, next_cycle };
                        send_cart(&s, &pool, &rq, 3, TAG_NB_REQUEST, s.nb[d], mt->sz_nbreq);
                        s.inv_msgs_sent++; s.inv_bytes_sent += mt->sz_nbreq;
                        s.outstanding_replies++; s.n_nb_requests++;
                    }
                }
            } else {
                s.in_reported_incident = 0;
            }
            next_cycle++; busy = 1;
        }

        /* ---- 2. neighbour messages (bounded per pass so base messages and timeouts keep progressing) ---- */
        for (int budget = 0; budget < MSG_BUDGET; budget++) {
            int flag = 0;
            MPI_Iprobe(MPI_ANY_SOURCE, MPI_ANY_TAG, cart, &flag, &st);
            if (!flag) break;
            busy = 1;
            if (st.MPI_TAG == TAG_NB_REQUEST) {
                NbRequest rq;
                MPI_Recv(&rq, 3, MPI_INT, st.MPI_SOURCE, TAG_NB_REQUEST, cart, MPI_STATUS_IGNORE);
                s.cum_msgs++; s.cum_bytes += mt->sz_nbreq;
                if (scenario_reply_delay_active(&s) && nheld < MAX_HELD) {   /* scenario 6 only */
                    held[nheld].req = rq; held[nheld].from = st.MPI_SOURCE;
                    held[nheld].release = now + scenario_reply_delay_sec(); nheld++;
                    log_event(&s, "reply_delayed", s.cycle, "scenario 6 artificial delay");
                } else {
                    reply_to(&s, &pool, &rq, st.MPI_SOURCE);
                }
            } else if (st.MPI_TAG == TAG_NB_REPLY) {
                NbReply rp;
                MPI_Recv(&rp, 4, MPI_INT, st.MPI_SOURCE, TAG_NB_REPLY, cart, MPI_STATUS_IGNORE);
                s.cum_msgs++; s.cum_bytes += mt->sz_nbrep;
                s.outstanding_replies--;
                if (inv_record_reply(&s, &rp)) {
                    s.inv_msgs_recv++; s.inv_bytes_recv += mt->sz_nbrep;
                    log_rtt(&s, "NB_REQ_REPLY", rp.node, s.inv_cycle, mt->sz_nbreq + mt->sz_nbrep,
                            MPI_Wtime() - s.inv_t_start);
                } else {
                    char det[64]; snprintf(det, sizeof(det), "late reply from %d discarded", rp.node);
                    log_event(&s, "late_reply", s.cycle, det);
                }
            } else if (st.MPI_TAG == TAG_NB_DONE) {
                int who;
                MPI_Recv(&who, 1, MPI_INT, st.MPI_SOURCE, TAG_NB_DONE, cart, MPI_STATUS_IGNORE);
                s.cum_msgs++; s.cum_bytes += mt->sz_int;
                done_recv++;
            } else {
                fprintf(stderr, "node %d: unexpected tag %d\n", node, st.MPI_TAG);
                MPI_Abort(MPI_COMM_WORLD, 2);
            }
        }

        /* release replies held back by the scenario-6 delay */
        for (int i = 0; i < nheld; ) {
            if (now >= held[i].release) {
                reply_to(&s, &pool, &held[i].req, held[i].from);
                held[i] = held[--nheld]; busy = 1;
            } else i++;
        }

        /* ---- 3. base-station messages ---- */
        for (int budget = 0; budget < MSG_BUDGET; budget++) {
            int flag = 0;
            MPI_Iprobe(0, MPI_ANY_TAG, MPI_COMM_WORLD, &flag, &st);
            if (!flag) break;
            busy = 1;
            if (st.MPI_TAG == TAG_BASE_REPLY) {
                BaseReply br;
                MPI_Recv(&br, 1, mt->breply_t, 0, TAG_BASE_REPLY, MPI_COMM_WORLD, MPI_STATUS_IGNORE);
                s.awaiting_base = 0;
                log_rtt(&s, "REPORT_REPLY", -1, s.inv_cycle, mt->sz_report + mt->sz_breply, MPI_Wtime() - br.t_echo);
                char det[160]; int off = 0;
                if (br.status == REPLY_NONE_NEARBY) off = snprintf(det, sizeof(det), "base: no nodes available nearby");
                else {
                    off = snprintf(det, sizeof(det), "base: possible available candidates");
                    for (int i = 0; i < br.n_cand && off < (int)sizeof(det) - 8; i++)
                        off += snprintf(det + off, sizeof(det) - off, " %d", br.cand[i]);
                }
                log_event(&s, "forward_to_EVs", s.cycle, det);
            } else if (st.MPI_TAG == TAG_TERMINATE) {
                int dummy;
                MPI_Recv(&dummy, 1, MPI_INT, 0, TAG_TERMINATE, MPI_COMM_WORLD, MPI_STATUS_IGNORE);
                if (state == ST_RUN) { state = ST_STOPPING; log_event(&s, "terminate_received", s.cycle, ""); }
            } else {
                fprintf(stderr, "node %d: unexpected base tag %d\n", node, st.MPI_TAG);
                MPI_Abort(MPI_COMM_WORLD, 2);
            }
        }

        /* ---- 4. investigation: timeout / decision ---- */
        if (s.inv_active) {
            if (!inv_complete(&s) && MPI_Wtime() - s.inv_t_start > cfg->timeout_sec) inv_timeout(&s);
            if (inv_complete(&s)) {
                busy = 1;
                if (!node_congested(&s, s.free_now)) {
                    /* checked BEFORE any decision: the node recovered while waiting for neighbour replies,
                     * so neither a local redirect nor a base report is needed (reporting would also make
                     * the base treat a node with free ports as congested) */
                    char det[128];
                    snprintf(det, sizeof(det), "reason=local_recovered; free_at_detection=%d; free_now=%d (cycle %d); no redirect; no report",
                             s.inv_free_self, s.free_now, s.cycle);
                    inv_cancel(&s);
                    log_event(&s, "report_cancelled", s.inv_cycle, det);
                } else if (inv_decide(&s) < 0) {                /* still congested, no available neighbour */
                    if (state == ST_RUN) {
                        SendSlot *sl = pool_get(&pool);
                        build_report(&s, &sl->buf.r, MPI_Wtime());
                        MPI_Isend(&sl->buf.r, 1, mt->report_t, 0, TAG_REPORT, MPI_COMM_WORLD, &sl->req);
                        s.awaiting_base = 1;
                    } else {
                        log_event(&s, "report_suppressed", s.inv_cycle, "termination in progress");
                    }
                }
            }
        }

        /* ---- 5. shutdown state machine ---- */
        if (state == ST_STOPPING && !s.inv_active) {
            for (int d = 0; d < MAX_NB; d++) if (s.nb[d] >= 0)
                send_cart(&s, &pool, &node, 1, TAG_NB_DONE, s.nb[d], mt->sz_int);
            state = ST_DRAINING; busy = 1;
        }
        if (state == ST_DRAINING && done_recv == s.n_nb && s.outstanding_replies == 0 &&
            !s.awaiting_base && nheld == 0 && pool_busy(&pool) == 0) {
            AckMsg ack = { node, s.cum_msgs, s.cum_bytes, s.n_reports, s.n_timeouts, s.n_ticks, s.n_nb_requests };
            MPI_Send(&ack, ACK_NINTS, MPI_INT, 0, TAG_ACK, MPI_COMM_WORLD);
            log_event(&s, "ack_sent", s.cycle, "");
            state = ST_FINISHED;
        }

        if (!busy) poll_idle();
    }

    pool_waitall(&pool);
    char det[96];
    snprintf(det, sizeof(det), "capacity=%d; peak_in_flight=%d; waits_for_free_slot=%ld", pool.n, pool.peak, pool.waits);
    log_event(&s, "send_pool", s.cycle, det);
    pool_free(&pool);
    return 0;
}
