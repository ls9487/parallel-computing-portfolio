/*
 * FIT3143 Lab 3 - Task 1, version N1 (blocking).
 *
 * All sends: MPI_Bsend into an explicitly attached, bounded buffer (sized with
 *   MPI_Pack_size + MPI_BSEND_OVERHEAD), so correctness never relies on implicit eager buffering.
 * Waiting for neighbour replies, for the base-station reply and for neighbour DONEs:
 *   blocking MPI_Probe + MPI_Recv. While blocked waiting for neighbour replies the node
 *   still answers neighbour requests that arrive (otherwise two congested neighbours would
 *   wait for each other forever). It cannot run cycles or see TERMINATE meanwhile, and a
 *   blocking probe cannot time out -> N1 has no reply timeout (documented limitation).
 * Between cycles (idle pacing) the node checks for arrivals with MPI_Iprobe and sleeps:
 *   a purely blocking probe would never wake up for the next cycle when no message arrives.
 */
#define _POSIX_C_SOURCE 200809L
#include "node_common.h"
#include <stdlib.h>
#include <string.h>

const char *node_version_name(void) { return "N1"; }

#define BSEND_SLOTS 64   /* >> worst case in flight: 4 requests + 4 replies + 4 DONE + report + TICK + ACK */

static int handle_cart_msg(NodeState *s, MPI_Status *st, int *done_recv) {
    const MsgTypes *mt = s->mt;
    if (st->MPI_TAG == TAG_NB_REQUEST) {
        NbRequest rq;
        MPI_Recv(&rq, 3, MPI_INT, st->MPI_SOURCE, TAG_NB_REQUEST, s->cart, MPI_STATUS_IGNORE);
        s->cum_msgs++; s->cum_bytes += mt->sz_nbreq;
        NbReply rp = { rq.req_id, s->node, s->free_now, s->cycle };
        MPI_Bsend(&rp, 4, MPI_INT, st->MPI_SOURCE, TAG_NB_REPLY, s->cart);
        s->cum_msgs++; s->cum_bytes += mt->sz_nbrep;
    } else if (st->MPI_TAG == TAG_NB_REPLY) {
        NbReply rp;
        MPI_Recv(&rp, 4, MPI_INT, st->MPI_SOURCE, TAG_NB_REPLY, s->cart, MPI_STATUS_IGNORE);
        s->cum_msgs++; s->cum_bytes += mt->sz_nbrep;
        s->outstanding_replies--;
        if (inv_record_reply(s, &rp)) {
            s->inv_msgs_recv++; s->inv_bytes_recv += mt->sz_nbrep;
            log_rtt(s, "NB_REQ_REPLY", rp.node, s->inv_cycle, mt->sz_nbreq + mt->sz_nbrep,
                    MPI_Wtime() - s->inv_t_start);
        }
    } else if (st->MPI_TAG == TAG_NB_DONE) {
        int who;
        MPI_Recv(&who, 1, MPI_INT, st->MPI_SOURCE, TAG_NB_DONE, s->cart, MPI_STATUS_IGNORE);
        s->cum_msgs++; s->cum_bytes += mt->sz_int;
        (*done_recv)++;
    } else {
        fprintf(stderr, "node %d: unexpected tag %d\n", s->node, st->MPI_TAG);
        MPI_Abort(MPI_COMM_WORLD, 2);
    }
    return 0;
}

/* returns 1 if TERMINATE was received */
static int handle_base_msg(NodeState *s, MPI_Status *st) {
    if (st->MPI_TAG == TAG_BASE_REPLY) {
        BaseReply br;
        MPI_Recv(&br, 1, s->mt->breply_t, 0, TAG_BASE_REPLY, MPI_COMM_WORLD, MPI_STATUS_IGNORE);
        s->awaiting_base = 0;
        log_rtt(s, "REPORT_REPLY", -1, s->inv_cycle, s->mt->sz_report + s->mt->sz_breply, MPI_Wtime() - br.t_echo);
        char det[160]; int off;
        if (br.status == REPLY_NONE_NEARBY) off = snprintf(det, sizeof(det), "base: no nodes available nearby");
        else {
            off = snprintf(det, sizeof(det), "base: possible available candidates");
            for (int i = 0; i < br.n_cand && off < (int)sizeof(det) - 8; i++)
                off += snprintf(det + off, sizeof(det) - off, " %d", br.cand[i]);
        }
        log_event(s, "forward_to_EVs", s->cycle, det);
        return 0;
    } else if (st->MPI_TAG == TAG_TERMINATE) {
        int dummy;
        MPI_Recv(&dummy, 1, MPI_INT, 0, TAG_TERMINATE, MPI_COMM_WORLD, MPI_STATUS_IGNORE);
        log_event(s, "terminate_received", s->cycle, "");
        return 1;
    }
    fprintf(stderr, "node %d: unexpected base tag %d\n", s->node, st->MPI_TAG);
    MPI_Abort(MPI_COMM_WORLD, 2);
    return 0;
}

int run_node(const Config *cfg, const MsgTypes *mt, MPI_Comm cart, int node, double t0, FILE *csv) {
    NodeState s;
    if (node_state_init(&s, cfg, mt, cart, node, csv) != 0) return -1;

    /* bounded buffer for MPI_Bsend */
    int ps, maxp = 0;
    MPI_Pack_size(1, mt->report_t, MPI_COMM_WORLD, &ps);      if (ps > maxp) maxp = ps;
    MPI_Pack_size(ACK_NINTS, MPI_INT, MPI_COMM_WORLD, &ps);   if (ps > maxp) maxp = ps;
    MPI_Pack_size(4, MPI_INT, MPI_COMM_WORLD, &ps);           if (ps > maxp) maxp = ps;
    int bufsize = BSEND_SLOTS * (maxp + MPI_BSEND_OVERHEAD);
    void *bbuf = malloc((size_t)bufsize);
    if (!bbuf) { fprintf(stderr, "node %d: Bsend buffer allocation failed\n", node); return -1; }
    MPI_Buffer_attach(bbuf, bufsize);

    int terminate = 0, done_recv = 0, next_cycle = 0;
    MPI_Status st;

    while (!terminate) {
        /* ---- idle pacing until the next cycle: serve requests, watch for TERMINATE ---- */
        while (!terminate && MPI_Wtime() < t0 + next_cycle * cfg->period_sec) {
            int flag = 0, any = 0;
            MPI_Iprobe(MPI_ANY_SOURCE, MPI_ANY_TAG, cart, &flag, &st);
            if (flag) { handle_cart_msg(&s, &st, &done_recv); any = 1; }
            MPI_Iprobe(0, MPI_ANY_TAG, MPI_COMM_WORLD, &flag, &st);
            if (flag) { if (handle_base_msg(&s, &st)) terminate = 1; any = 1; }
            if (!any) poll_idle();
        }
        if (terminate) break;

        /* ---- cycle ---- */
        node_update_ports(&s, next_cycle);
        if (node == 0) { MPI_Bsend(&next_cycle, 1, MPI_INT, 0, TAG_TICK, MPI_COMM_WORLD); s.n_ticks++; }

        if (node_congested(&s, s.free_now)) {
            inv_begin(&s, next_cycle, MPI_Wtime());
            for (int d = 0; d < MAX_NB; d++) if (s.nb[d] >= 0) {
                NbRequest rq = { s.inv_req_id, node, next_cycle };
                MPI_Bsend(&rq, 3, MPI_INT, s.nb[d], TAG_NB_REQUEST, cart);
                s.cum_msgs++; s.cum_bytes += mt->sz_nbreq;
                s.inv_msgs_sent++; s.inv_bytes_sent += mt->sz_nbreq;
                s.outstanding_replies++; s.n_nb_requests++;
            }
            /* blocking wait for all replies, answering neighbour requests meanwhile */
            while (!inv_complete(&s)) {
                MPI_Probe(MPI_ANY_SOURCE, MPI_ANY_TAG, cart, &st);
                handle_cart_msg(&s, &st, &done_recv);
            }
            if (inv_decide(&s) < 0) {
                Report r; build_report(&s, &r, MPI_Wtime());
                MPI_Bsend(&r, 1, mt->report_t, 0, TAG_REPORT, MPI_COMM_WORLD);
                s.awaiting_base = 1;
                /* blocking wait for the base reply; TERMINATE may arrive first */
                while (s.awaiting_base) {
                    MPI_Probe(0, MPI_ANY_TAG, MPI_COMM_WORLD, &st);
                    if (handle_base_msg(&s, &st)) terminate = 1;
                }
            }
        } else {
            s.in_reported_incident = 0;
        }
        next_cycle++;
    }

    /* ---- shutdown: DONE to neighbours, drain until every neighbour's DONE arrived ---- */
    for (int d = 0; d < MAX_NB; d++) if (s.nb[d] >= 0) {
        MPI_Bsend(&node, 1, MPI_INT, s.nb[d], TAG_NB_DONE, cart);
        s.cum_msgs++; s.cum_bytes += mt->sz_int;
    }
    while (done_recv < s.n_nb) {
        MPI_Probe(MPI_ANY_SOURCE, MPI_ANY_TAG, cart, &st);
        handle_cart_msg(&s, &st, &done_recv);
    }
    /* own requests: none outstanding (N1 never leaves an investigation early) */
    AckMsg ack = { node, s.cum_msgs, s.cum_bytes, s.n_reports, s.n_timeouts, s.n_ticks, s.n_nb_requests };
    MPI_Bsend(&ack, ACK_NINTS, MPI_INT, 0, TAG_ACK, MPI_COMM_WORLD);
    log_event(&s, "ack_sent", s.cycle, "");

    void *det_buf; int det_size;
    MPI_Buffer_detach(&det_buf, &det_size);    /* waits until all buffered messages are delivered */
    free(det_buf);
    return 0;
}
