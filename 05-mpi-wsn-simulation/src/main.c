/*
 * FIT3143 Lab 3 - main.c
 * MPI initialisation (MPI_THREAD_FUNNELED), argument validation, communicator split,
 * 2D Cartesian virtual topology for the charging nodes, calibration, then dispatch to
 * run_base() (world rank 0) or run_node() (world ranks 1..m*n).
 */
#include "common.h"
#include <stdlib.h>
#include <string.h>
#include <omp.h>

int main(int argc, char **argv) {
    int provided;
    MPI_Init_thread(&argc, &argv, MPI_THREAD_FUNNELED, &provided);
    int rank, size;
    MPI_Comm_rank(MPI_COMM_WORLD, &rank);
    MPI_Comm_size(MPI_COMM_WORLD, &size);

    if (provided < MPI_THREAD_FUNNELED) {
        if (rank == 0) fprintf(stderr, "ERROR: MPI_THREAD_FUNNELED not supported\n");
        MPI_Finalize(); return 1;
    }
    Config cfg;
    if (parse_args(argc, argv, &cfg, rank) != 0) { MPI_Finalize(); return 1; }
    if (size != cfg.rows * cfg.cols + 1) {
        if (rank == 0) fprintf(stderr, "ERROR: %d processes, but a %dx%d grid needs %d (nodes + base station)\n",
                               size, cfg.rows, cfg.cols, cfg.rows * cfg.cols + 1);
        MPI_Finalize(); return 1;
    }
    omp_set_dynamic(0);

    MsgTypes mt;
    create_msg_types(&mt);

    /* base station (colour 0) vs charging nodes (colour 1); key = world rank keeps the order */
    MPI_Comm split_comm;
    MPI_Comm_split(MPI_COMM_WORLD, rank == 0 ? 0 : 1, rank, &split_comm);

    int rc = 0;
    if (rank == 0) {
        FILE *rtt = open_out(&cfg, "base_rtt.csv");
        if (!rtt) MPI_Abort(MPI_COMM_WORLD, 1);
        fprintf(rtt, "kind,type,peer,cycle,payload_bytes,value_us,detail\n");
        log_resources(rtt, rank, 0, -1);
        calibrate_base(&cfg, &mt, rtt);
        MPI_Barrier(MPI_COMM_WORLD);
        double t0 = MPI_Wtime(), c0 = cpu_seconds();
        rc = run_base(&cfg, &mt, t0, rtt);
        log_resources(rtt, rank, t0, c0);
        fclose(rtt);
    } else {
        int dims[2] = { cfg.rows, cfg.cols }, periods[2] = { 0, 0 };
        MPI_Comm cart;
        MPI_Cart_create(split_comm, 2, dims, periods, 0 /* no reorder */, &cart);
        int node; MPI_Comm_rank(cart, &node);
        if (node != rank - 1) {
            fprintf(stderr, "ERROR: cart rank %d != world rank %d - 1\n", node, rank);
            MPI_Abort(MPI_COMM_WORLD, 1);
        }
        char suf[64]; snprintf(suf, sizeof(suf), "node_%d.csv", node);
        FILE *csv = open_out(&cfg, suf);
        if (!csv) MPI_Abort(MPI_COMM_WORLD, 1);
        fprintf(csv, "kind,type,peer,cycle,payload_bytes,value_us,detail\n");
        log_resources(csv, rank, 0, -1);
        calibrate_node(&cfg, &mt, cart, node, csv);
        MPI_Barrier(MPI_COMM_WORLD);
        double t0 = MPI_Wtime(), c0 = cpu_seconds();
        rc = run_node(&cfg, &mt, cart, node, t0, csv);
        log_resources(csv, rank, t0, c0);
        fclose(csv);
        MPI_Comm_free(&cart);
    }
    if (rc != 0) { fprintf(stderr, "rank %d: run failed\n", rank); MPI_Abort(MPI_COMM_WORLD, 1); }

    MPI_Comm_free(&split_comm);
    free_msg_types(&mt);
    MPI_Finalize();
    return 0;
}
