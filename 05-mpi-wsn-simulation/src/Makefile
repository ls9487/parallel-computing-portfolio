# FIT3143 Lab 3 - builds the four compared combinations of Task 1 (N*) and Task 2 (B*) versions.
CC      = mpicc
CFLAGS  ?= -O2 -std=c11 -Wall -Wextra -fopenmp
LDFLAGS ?= -fopenmp
COMMON  = main.c common.c calibrate.c node_common.c base_common.c
HDRS    = common.h node_common.h base_common.h base_dispatch.inc

all: lab3_N1_B2 lab3_N2_B2 lab3_N2_B1 lab3_N2_B3 tools/check_candidates

# offline candidate checker (plain C, no MPI needed)
tools/check_candidates: tools/check_candidates.c
	gcc -O2 -std=c11 -Wall -Wextra -Wpedantic -o $@ $< -lm

lab3_N1_B2: $(COMMON) node_n1_blocking.c base_b2_iprobe.c $(HDRS)
	$(CC) $(CFLAGS) -o $@ $(COMMON) node_n1_blocking.c base_b2_iprobe.c $(LDFLAGS)
lab3_N2_B2: $(COMMON) node_n2_nonblocking.c base_b2_iprobe.c $(HDRS)
	$(CC) $(CFLAGS) -o $@ $(COMMON) node_n2_nonblocking.c base_b2_iprobe.c $(LDFLAGS)
lab3_N2_B1: $(COMMON) node_n2_nonblocking.c base_b1_blocking.c $(HDRS)
	$(CC) $(CFLAGS) -o $@ $(COMMON) node_n2_nonblocking.c base_b1_blocking.c $(LDFLAGS)
lab3_N2_B3: $(COMMON) node_n2_nonblocking.c base_b3_irecv_testany.c $(HDRS)
	$(CC) $(CFLAGS) -o $@ $(COMMON) node_n2_nonblocking.c base_b3_irecv_testany.c $(LDFLAGS)

# AddressSanitizer build of the final candidate (memory checking)
asan: $(COMMON) node_n2_nonblocking.c base_b2_iprobe.c $(HDRS)
	$(CC) -O1 -g -std=c11 -Wall -Wextra -fopenmp -fsanitize=address -fno-omit-frame-pointer \
	  -o lab3_N2_B2_asan $(COMMON) node_n2_nonblocking.c base_b2_iprobe.c -fopenmp -fsanitize=address

clean:
	rm -f lab3_N1_B2 lab3_N2_B2 lab3_N2_B1 lab3_N2_B3 lab3_N2_B2_asan tools/check_candidates
.PHONY: all clean asan
