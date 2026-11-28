////////////////////////////////////////////////////////////////////////////
// task2.c
// FIT3143 Lab 2 Task 2 - Hybrid Prime Search using Open MPI + OpenMP
//
// Design:
// - Odd-only segmented sieve.
// - SEGMENT_ODDS = 65536, selected by experiment.
// - Block-cyclic distribution across MPI ranks.
// - Within each MPI rank, OpenMP threads receive contiguous groups of the
//   rank-owned block ordinals. This preserves local block order.
// - Root reconstructs global block order, so no global qsort is required.
////////////////////////////////////////////////////////////////////////////

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <errno.h>
#include <limits.h>
#include <mpi.h>
#include <omp.h>

#define SEGMENT_ODDS 65536UL
#define OUTPUT_BUFFER_SIZE (8UL * 1024UL * 1024UL)

unsigned long* GenerateBasePrimes(unsigned long limit, int *pOutCount);

void SearchHybridBlockCyclic(unsigned long N,
                             unsigned long *pBasePrimes,
                             int basePrimeCount,
                             int my_rank,
                             int p,
                             unsigned long **ppLocalPrimes,
                             unsigned long *pLocalPrimeCount,
                             unsigned long **ppLocalSegmentCounts,
                             unsigned long *pLocalSegmentCount,
                             unsigned long *pTotalSegments,
                             int *pThreadsUsed);

int StorePrimesInSegmentThread(unsigned long low,
                               unsigned long segmentLength,
                               unsigned long *pBasePrimes,
                               int basePrimeCount,
                               unsigned char *pComposite,
                               unsigned long **ppThreadPrimes,
                               unsigned long *pThreadPrimeCount,
                               unsigned long *pPrimeCapacity,
                               unsigned long *pSegmentPrimeCount);

int EnsurePrimeCapacity(unsigned long **ppPrimes,
                        unsigned long *pPrimeCapacity,
                        unsigned long requiredCapacity);

int WriteSortedPrimes(char *pFilename,
                      unsigned long N,
                      unsigned long totalSegments,
                      int p,
                      unsigned long *pAllPrimes,
                      int *pPrimeCounts,
                      int *pPrimeDispls,
                      unsigned long *pAllSegmentCounts,
                      int *pSegmentDispls,
                      unsigned long totalPrimeCount);

int FlushOutputBuffer(FILE *pFile,
                      char *pOutputBuffer,
                      unsigned long *pBufferUsed);

int AppendUnsignedLong(FILE *pFile,
                       unsigned long value,
                       char *pOutputBuffer,
                       unsigned long *pBufferUsed);

int main(int argc, char *argv[])
{
    int my_rank;
    int p;
    int root = 0;
    int validInput = 1;
    int basePrimeCount = 0;
    int threadsUsed = 1;
    int minThreadsUsed = 1;
    int maxThreadsUsed = 1;
    int providedThreadLevel = MPI_THREAD_SINGLE;
    int i;

    unsigned long N = 0;
    unsigned long limit = 0;
    unsigned long totalSegments = 0;
    unsigned long localPrimeCount = 0;
    unsigned long localSegmentCount = 0;
    unsigned long totalLocalPrimeCount = 0;
    unsigned long totalPrimeCount = 0;

    unsigned long *pBasePrimes = NULL;
    unsigned long *pLocalPrimes = NULL;
    unsigned long *pLocalSegmentCounts = NULL;
    unsigned long *pAllPrimes = NULL;
    unsigned long *pAllSegmentCounts = NULL;
    unsigned long *pAllPrimeCountsUL = NULL;
    unsigned long *pAllSegmentCountsUL = NULL;

    int *pPrimeCounts = NULL;
    int *pPrimeDispls = NULL;
    int *pSegmentCounts = NULL;
    int *pSegmentDispls = NULL;

    char *pEnd = NULL;

    double overallStart;
    double overallEnd;
    double localOverallTime;
    double overallTime = 0.0;

    double baseStart = 0.0;
    double baseEnd = 0.0;
    double basePrimeTime = 0.0;

    double searchStart;
    double searchEnd;
    double localSearchTime;
    double maximumSearchTime = 0.0;

    double collectStart;
    double collectEnd;
    double localCollectionTime;
    double maximumCollectionTime = 0.0;

    double writeStart = 0.0;
    double writeEnd = 0.0;
    double fileWriteTime = 0.0;

    unsigned long dummy = 0;

    MPI_Init_thread(&argc, &argv, MPI_THREAD_FUNNELED, &providedThreadLevel);
    MPI_Comm_rank(MPI_COMM_WORLD, &my_rank);
    MPI_Comm_size(MPI_COMM_WORLD, &p);

    if(providedThreadLevel < MPI_THREAD_FUNNELED)
    {
        if(my_rank == root)
            fprintf(stderr, "Error: MPI runtime does not provide MPI_THREAD_FUNNELED.\n");
        MPI_Abort(MPI_COMM_WORLD, 1);
    }

    // End-to-end timer. MPI communication, OpenMP work and file output are included.
    overallStart = MPI_Wtime();

    // Prevent the OpenMP runtime from changing the requested thread count.
    omp_set_dynamic(0);

    // Root reads N from the command line.
    if(my_rank == root)
    {
        if(argc != 2)
        {
            printf("Error: invalid number of arguments.\n");
            printf("Usage: %s <n>\n", argv[0]);
            validInput = 0;
        }
        else
        {
            errno = 0;
            N = strtoul(argv[1], &pEnd, 10);

            if(argv[1][0] == '-' || errno == ERANGE ||
               pEnd == argv[1] || *pEnd != '\0' || N < 2)
            {
                printf("Error: n must be an integer greater than or equal to 2.\n");
                validInput = 0;
            }
        }
    }

    MPI_Bcast(&validInput, 1, MPI_INT, root, MPI_COMM_WORLD);

    if(!validInput)
    {
        MPI_Finalize();
        return 0;
    }

    MPI_Bcast(&N, 1, MPI_UNSIGNED_LONG, root, MPI_COMM_WORLD);

    // Generate odd base primes <= sqrt(N - 1) once at the root.
    limit = (unsigned long)sqrt((double)(N - 1));

    while((limit + 1) <= (N - 1) / (limit + 1))
        limit++;

    while(limit > 0 && limit > (N - 1) / limit)
        limit--;

    if(my_rank == root)
    {
        baseStart = MPI_Wtime();
        pBasePrimes = GenerateBasePrimes(limit, &basePrimeCount);
        baseEnd = MPI_Wtime();
        basePrimeTime = baseEnd - baseStart;

        if(limit >= 3 && pBasePrimes == NULL)
        {
            fprintf(stderr, "Error: failed to generate base primes.\n");
            MPI_Abort(MPI_COMM_WORLD, 1);
        }
    }

    MPI_Bcast(&basePrimeCount, 1, MPI_INT, root, MPI_COMM_WORLD);

    if(my_rank != root && basePrimeCount > 0)
    {
        pBasePrimes = (unsigned long*)malloc((unsigned long)basePrimeCount *
                                             sizeof(unsigned long));

        if(pBasePrimes == NULL)
        {
            fprintf(stderr,
                    "Rank %d: memory allocation failed for base primes.\n",
                    my_rank);
            MPI_Abort(MPI_COMM_WORLD, 1);
        }
    }

    if(basePrimeCount > 0)
    {
        MPI_Bcast(pBasePrimes, basePrimeCount, MPI_UNSIGNED_LONG,
                  root, MPI_COMM_WORLD);
    }

    // Align only the component search timer. The barrier is inside overall time.
    MPI_Barrier(MPI_COMM_WORLD);
    searchStart = MPI_Wtime();

    SearchHybridBlockCyclic(N,
                            pBasePrimes,
                            basePrimeCount,
                            my_rank,
                            p,
                            &pLocalPrimes,
                            &localPrimeCount,
                            &pLocalSegmentCounts,
                            &localSegmentCount,
                            &totalSegments,
                            &threadsUsed);

    searchEnd = MPI_Wtime();
    localSearchTime = searchEnd - searchStart;

    // Gather result sizes first, then variable-length result arrays.
    collectStart = MPI_Wtime();

    if(my_rank == root)
    {
        pAllPrimeCountsUL = (unsigned long*)malloc((unsigned long)p *
                                                   sizeof(unsigned long));
        pAllSegmentCountsUL = (unsigned long*)malloc((unsigned long)p *
                                                     sizeof(unsigned long));

        if(pAllPrimeCountsUL == NULL || pAllSegmentCountsUL == NULL)
        {
            fprintf(stderr,
                    "Error: root memory allocation failed for result counts.\n");
            MPI_Abort(MPI_COMM_WORLD, 1);
        }
    }

    MPI_Gather(&localPrimeCount, 1, MPI_UNSIGNED_LONG,
               pAllPrimeCountsUL, 1, MPI_UNSIGNED_LONG,
               root, MPI_COMM_WORLD);

    MPI_Gather(&localSegmentCount, 1, MPI_UNSIGNED_LONG,
               pAllSegmentCountsUL, 1, MPI_UNSIGNED_LONG,
               root, MPI_COMM_WORLD);

    if(my_rank == root)
    {
        unsigned long primeDispl = 0;
        unsigned long segmentDispl = 0;

        pPrimeCounts = (int*)malloc((unsigned long)p * sizeof(int));
        pPrimeDispls = (int*)malloc((unsigned long)p * sizeof(int));
        pSegmentCounts = (int*)malloc((unsigned long)p * sizeof(int));
        pSegmentDispls = (int*)malloc((unsigned long)p * sizeof(int));

        if(pPrimeCounts == NULL || pPrimeDispls == NULL ||
           pSegmentCounts == NULL || pSegmentDispls == NULL)
        {
            fprintf(stderr,
                    "Error: root memory allocation failed for gather metadata.\n");
            MPI_Abort(MPI_COMM_WORLD, 1);
        }

        for(i = 0; i < p; i++)
        {
            if(pAllPrimeCountsUL[i] > (unsigned long)INT_MAX ||
               pAllSegmentCountsUL[i] > (unsigned long)INT_MAX ||
               primeDispl > (unsigned long)INT_MAX ||
               segmentDispl > (unsigned long)INT_MAX)
            {
                fprintf(stderr,
                        "Error: result is too large for MPI_Gatherv int counts.\n");
                MPI_Abort(MPI_COMM_WORLD, 1);
            }

            pPrimeCounts[i] = (int)pAllPrimeCountsUL[i];
            pPrimeDispls[i] = (int)primeDispl;
            primeDispl += pAllPrimeCountsUL[i];

            pSegmentCounts[i] = (int)pAllSegmentCountsUL[i];
            pSegmentDispls[i] = (int)segmentDispl;
            segmentDispl += pAllSegmentCountsUL[i];
        }

        if(primeDispl > (unsigned long)INT_MAX ||
           segmentDispl > (unsigned long)INT_MAX)
        {
            fprintf(stderr,
                    "Error: gathered result exceeds MPI_Gatherv range.\n");
            MPI_Abort(MPI_COMM_WORLD, 1);
        }

        if(segmentDispl != totalSegments)
        {
            fprintf(stderr,
                    "Error: segment metadata does not cover all segments.\n");
            MPI_Abort(MPI_COMM_WORLD, 1);
        }

        totalLocalPrimeCount = primeDispl;

        if(totalLocalPrimeCount > 0)
        {
            pAllPrimes = (unsigned long*)malloc(totalLocalPrimeCount *
                                                sizeof(unsigned long));

            if(pAllPrimes == NULL)
            {
                fprintf(stderr,
                        "Error: root memory allocation failed for gathered primes.\n");
                MPI_Abort(MPI_COMM_WORLD, 1);
            }
        }

        if(totalSegments > 0)
        {
            pAllSegmentCounts =
                (unsigned long*)malloc(totalSegments * sizeof(unsigned long));

            if(pAllSegmentCounts == NULL)
            {
                fprintf(stderr,
                        "Error: root memory allocation failed for segment metadata.\n");
                MPI_Abort(MPI_COMM_WORLD, 1);
            }
        }
    }

    MPI_Gatherv((localSegmentCount > 0) ? pLocalSegmentCounts : &dummy,
                (int)localSegmentCount,
                MPI_UNSIGNED_LONG,
                pAllSegmentCounts,
                pSegmentCounts,
                pSegmentDispls,
                MPI_UNSIGNED_LONG,
                root,
                MPI_COMM_WORLD);

    MPI_Gatherv((localPrimeCount > 0) ? pLocalPrimes : &dummy,
                (int)localPrimeCount,
                MPI_UNSIGNED_LONG,
                pAllPrimes,
                pPrimeCounts,
                pPrimeDispls,
                MPI_UNSIGNED_LONG,
                root,
                MPI_COMM_WORLD);

    collectEnd = MPI_Wtime();
    localCollectionTime = collectEnd - collectStart;

    // Root writes B0, B1, B2, ... in global block order.
    if(my_rank == root)
    {
        totalPrimeCount = totalLocalPrimeCount;
        if(N > 2)
            totalPrimeCount++;

        writeStart = MPI_Wtime();

        if(!WriteSortedPrimes("Hybrid_Primes.txt",
                              N,
                              totalSegments,
                              p,
                              pAllPrimes,
                              pPrimeCounts,
                              pPrimeDispls,
                              pAllSegmentCounts,
                              pSegmentDispls,
                              totalPrimeCount))
        {
            fprintf(stderr, "Error: failed to write Hybrid_Primes.txt.\n");
            MPI_Abort(MPI_COMM_WORLD, 1);
        }

        writeEnd = MPI_Wtime();
        fileWriteTime = writeEnd - writeStart;
    }

    overallEnd = MPI_Wtime();
    localOverallTime = overallEnd - overallStart;

    // Timing and reporting reductions occur after the measured interval.
    MPI_Reduce(&localOverallTime, &overallTime, 1, MPI_DOUBLE, MPI_MAX,
               root, MPI_COMM_WORLD);

    MPI_Reduce(&localSearchTime, &maximumSearchTime, 1, MPI_DOUBLE, MPI_MAX,
               root, MPI_COMM_WORLD);

    MPI_Reduce(&localCollectionTime, &maximumCollectionTime, 1, MPI_DOUBLE,
               MPI_MAX, root, MPI_COMM_WORLD);

    MPI_Reduce(&threadsUsed, &minThreadsUsed, 1, MPI_INT, MPI_MIN,
               root, MPI_COMM_WORLD);

    MPI_Reduce(&threadsUsed, &maxThreadsUsed, 1, MPI_INT, MPI_MAX,
               root, MPI_COMM_WORLD);

    if(my_rank == root)
    {
        printf("Prime search complete.\n");
        printf("N: %lu\n", N);
        printf("MPI processes: %d\n", p);
        printf("OpenMP threads per process: %d\n", threadsUsed);
        printf("Total workers: %lu\n",
               (unsigned long)p * (unsigned long)threadsUsed);
        printf("MPI workload method: Block-Cyclic\n");
        printf("OpenMP rank-local distribution: Contiguous local block ordinals\n");
        printf("Segment size (odd candidates): %lu\n", SEGMENT_ODDS);
        printf("Prime count: %lu\n", totalPrimeCount);
        printf("Base-prime time (s): %lf\n", basePrimeTime);
        printf("Maximum hybrid search time (s): %lf\n", maximumSearchTime);
        printf("Maximum result collection time (s): %lf\n",
               maximumCollectionTime);
        printf("Prime file write time (s): %lf\n", fileWriteTime);
        printf("Overall time (s): %lf\n", overallTime);
        printf("Output file: Hybrid_Primes.txt\n");

        if(minThreadsUsed != maxThreadsUsed)
        {
            fprintf(stderr,
                    "Warning: ranks used different OpenMP thread counts (%d to %d).\n",
                    minThreadsUsed, maxThreadsUsed);
        }
    }

    free(pBasePrimes);
    free(pLocalPrimes);
    free(pLocalSegmentCounts);

    if(my_rank == root)
    {
        free(pAllPrimes);
        free(pAllSegmentCounts);
        free(pAllPrimeCountsUL);
        free(pAllSegmentCountsUL);
        free(pPrimeCounts);
        free(pPrimeDispls);
        free(pSegmentCounts);
        free(pSegmentDispls);
    }

    MPI_Finalize();
    return 0;
}

////////////////////////////////////////////////////////////////////////////
// GenerateBasePrimes
////////////////////////////////////////////////////////////////////////////
unsigned long* GenerateBasePrimes(unsigned long limit, int *pOutCount)
{
    unsigned long i, j, p;
    unsigned long oddCount;
    int primeCount = 0;
    int primeIndex = 0;
    unsigned char *pComposite = NULL;
    unsigned long *pBasePrimes = NULL;

    *pOutCount = 0;

    if(limit < 3)
        return NULL;

    oddCount = (limit - 1) / 2;

    pComposite = (unsigned char*)calloc(oddCount, sizeof(unsigned char));
    if(pComposite == NULL)
        return NULL;

    for(i = 0; i < oddCount; i++)
    {
        p = (2 * i) + 3;

        if(p > limit / p)
            break;

        if(pComposite[i] == 0)
        {
            j = ((p * p) - 3) / 2;

            while(j < oddCount)
            {
                pComposite[j] = 1;
                j += p;
            }
        }
    }

    for(i = 0; i < oddCount; i++)
    {
        if(pComposite[i] == 0)
            primeCount++;
    }

    pBasePrimes = (unsigned long*)malloc((unsigned long)primeCount *
                                         sizeof(unsigned long));

    if(pBasePrimes == NULL)
    {
        free(pComposite);
        return NULL;
    }

    for(i = 0; i < oddCount; i++)
    {
        if(pComposite[i] == 0)
        {
            pBasePrimes[primeIndex] = (2 * i) + 3;
            primeIndex++;
        }
    }

    free(pComposite);

    *pOutCount = primeCount;
    return pBasePrimes;
}

////////////////////////////////////////////////////////////////////////////
// SearchHybridBlockCyclic
//
// MPI ownership:
//   global block i belongs to rank (i mod p).
//
// Within one rank, local block ordinals 0,1,2,... are divided into contiguous
// ordinal ranges across OpenMP threads. Therefore thread 0 owns the earliest
// local ordinals, then thread 1, and so on. Concatenating thread-local prime
// arrays in thread order preserves the rank's local block order, which lets
// the existing root reconstruction logic write a globally sorted result.
////////////////////////////////////////////////////////////////////////////
void SearchHybridBlockCyclic(unsigned long N,
                             unsigned long *pBasePrimes,
                             int basePrimeCount,
                             int my_rank,
                             int p,
                             unsigned long **ppLocalPrimes,
                             unsigned long *pLocalPrimeCount,
                             unsigned long **ppLocalSegmentCounts,
                             unsigned long *pLocalSegmentCount,
                             unsigned long *pTotalSegments,
                             int *pThreadsUsed)
{
    unsigned long totalOdds;
    unsigned long totalSegments;
    unsigned long localSegmentCount;
    unsigned long totalPrimeCount = 0;
    unsigned long copiedPrimeCount = 0;
    unsigned long countedSegmentPrimes = 0;

    unsigned long *pLocalPrimes = NULL;
    unsigned long *pLocalSegmentCounts = NULL;
    unsigned long **ppThreadPrimes = NULL;
    unsigned long *pThreadPrimeCounts = NULL;
    int *pThreadErrors = NULL;

    int maxThreads;
    int threadsUsed = 1;
    int t;

    *ppLocalPrimes = NULL;
    *pLocalPrimeCount = 0;
    *ppLocalSegmentCounts = NULL;
    *pLocalSegmentCount = 0;
    *pTotalSegments = 0;
    *pThreadsUsed = 1;

    if(N <= 3)
        return;

    totalOdds = (N - 2) / 2;
    totalSegments = (totalOdds + SEGMENT_ODDS - 1) / SEGMENT_ODDS;
    *pTotalSegments = totalSegments;

    if((unsigned long)my_rank < totalSegments)
    {
        localSegmentCount =
            ((totalSegments - 1 - (unsigned long)my_rank) /
             (unsigned long)p) + 1;
    }
    else
    {
        localSegmentCount = 0;
    }

    *pLocalSegmentCount = localSegmentCount;

    if(localSegmentCount == 0)
        return;

    pLocalSegmentCounts =
        (unsigned long*)calloc(localSegmentCount, sizeof(unsigned long));

    maxThreads = omp_get_max_threads();
    if(maxThreads < 1)
        maxThreads = 1;

    ppThreadPrimes =
        (unsigned long**)calloc((unsigned long)maxThreads,
                                sizeof(unsigned long*));
    pThreadPrimeCounts =
        (unsigned long*)calloc((unsigned long)maxThreads,
                               sizeof(unsigned long));
    pThreadErrors =
        (int*)calloc((unsigned long)maxThreads, sizeof(int));

    if(pLocalSegmentCounts == NULL || ppThreadPrimes == NULL ||
       pThreadPrimeCounts == NULL || pThreadErrors == NULL)
    {
        fprintf(stderr,
                "Rank %d: memory allocation failed for hybrid metadata.\n",
                my_rank);
        free(pLocalSegmentCounts);
        free(ppThreadPrimes);
        free(pThreadPrimeCounts);
        free(pThreadErrors);
        MPI_Abort(MPI_COMM_WORLD, 1);
    }

    #pragma omp parallel shared(threadsUsed, pLocalSegmentCounts, ppThreadPrimes, pThreadPrimeCounts, pThreadErrors)
    {
        int my_thread = omp_get_thread_num();
        int num_threads = omp_get_num_threads();
        unsigned long threadBase;
        unsigned long threadRemain;
        unsigned long threadStart;
        unsigned long threadLength;
        unsigned long localOrdinal;
        unsigned long localEnd;
        unsigned long segmentIndex;
        unsigned long globalStartIndex;
        unsigned long segmentLength;
        unsigned long low;
        unsigned long segmentPrimeCount;
        unsigned long threadPrimeCount = 0;
        unsigned long primeCapacity = SEGMENT_ODDS;
        unsigned long *pThreadPrimes = NULL;
        unsigned char *pComposite = NULL;

        #pragma omp single
        {
            threadsUsed = num_threads;
            *pThreadsUsed = num_threads;
        }

        threadBase = localSegmentCount / (unsigned long)num_threads;
        threadRemain = localSegmentCount % (unsigned long)num_threads;

        if((unsigned long)my_thread < threadRemain)
        {
            threadLength = threadBase + 1;
            threadStart = (unsigned long)my_thread * threadLength;
        }
        else
        {
            threadLength = threadBase;
            threadStart = (threadRemain * (threadBase + 1)) +
                          (((unsigned long)my_thread - threadRemain) * threadBase);
        }

        if(threadLength > 0)
        {
            pComposite = (unsigned char*)malloc(SEGMENT_ODDS *
                                                sizeof(unsigned char));
            pThreadPrimes = (unsigned long*)malloc(primeCapacity *
                                                   sizeof(unsigned long));

            if(pComposite == NULL || pThreadPrimes == NULL)
            {
                pThreadErrors[my_thread] = 1;
                free(pComposite);
                free(pThreadPrimes);
                pComposite = NULL;
                pThreadPrimes = NULL;
            }
            else
            {
                localEnd = threadStart + threadLength;

                for(localOrdinal = threadStart;
                    localOrdinal < localEnd;
                    localOrdinal++)
                {
                    segmentIndex = (unsigned long)my_rank +
                                   (localOrdinal * (unsigned long)p);
                    globalStartIndex = segmentIndex * SEGMENT_ODDS;

                    segmentLength = totalOdds - globalStartIndex;
                    if(segmentLength > SEGMENT_ODDS)
                        segmentLength = SEGMENT_ODDS;

                    low = 3 + (2 * globalStartIndex);

                    if(!StorePrimesInSegmentThread(low,
                                                   segmentLength,
                                                   pBasePrimes,
                                                   basePrimeCount,
                                                   pComposite,
                                                   &pThreadPrimes,
                                                   &threadPrimeCount,
                                                   &primeCapacity,
                                                   &segmentPrimeCount))
                    {
                        pThreadErrors[my_thread] = 1;
                        break;
                    }

                    pLocalSegmentCounts[localOrdinal] = segmentPrimeCount;
                }
            }
        }

        free(pComposite);

        if(pThreadErrors[my_thread] == 0)
        {
            if(threadPrimeCount > 0)
            {
                unsigned long *pReduced =
                    (unsigned long*)realloc(pThreadPrimes,
                                            threadPrimeCount *
                                            sizeof(unsigned long));
                if(pReduced != NULL)
                    pThreadPrimes = pReduced;
            }
            else
            {
                free(pThreadPrimes);
                pThreadPrimes = NULL;
            }

            ppThreadPrimes[my_thread] = pThreadPrimes;
            pThreadPrimeCounts[my_thread] = threadPrimeCount;
        }
        else
        {
            free(pThreadPrimes);
        }
    }

    for(t = 0; t < threadsUsed; t++)
    {
        if(pThreadErrors[t] != 0)
        {
            fprintf(stderr,
                    "Rank %d: memory allocation failed inside hybrid search.\n",
                    my_rank);

            for(t = 0; t < threadsUsed; t++)
                free(ppThreadPrimes[t]);

            free(pLocalSegmentCounts);
            free(ppThreadPrimes);
            free(pThreadPrimeCounts);
            free(pThreadErrors);
            MPI_Abort(MPI_COMM_WORLD, 1);
        }

        totalPrimeCount += pThreadPrimeCounts[t];
    }

    for(unsigned long localOrdinal = 0;
        localOrdinal < localSegmentCount;
        localOrdinal++)
    {
        countedSegmentPrimes += pLocalSegmentCounts[localOrdinal];
    }

    if(countedSegmentPrimes != totalPrimeCount)
    {
        fprintf(stderr,
                "Rank %d: local segment counts do not match local prime count.\n",
                my_rank);

        for(t = 0; t < threadsUsed; t++)
            free(ppThreadPrimes[t]);

        free(pLocalSegmentCounts);
        free(ppThreadPrimes);
        free(pThreadPrimeCounts);
        free(pThreadErrors);
        MPI_Abort(MPI_COMM_WORLD, 1);
    }

    if(totalPrimeCount > 0)
    {
        pLocalPrimes = (unsigned long*)malloc(totalPrimeCount *
                                             sizeof(unsigned long));

        if(pLocalPrimes == NULL)
        {
            fprintf(stderr,
                    "Rank %d: memory allocation failed while flattening hybrid results.\n",
                    my_rank);

            for(t = 0; t < threadsUsed; t++)
                free(ppThreadPrimes[t]);

            free(pLocalSegmentCounts);
            free(ppThreadPrimes);
            free(pThreadPrimeCounts);
            free(pThreadErrors);
            MPI_Abort(MPI_COMM_WORLD, 1);
        }
    }

    // Thread ranges are contiguous in local-ordinal order, so concatenating
    // thread 0, thread 1, ... preserves the rank's local segment order.
    for(t = 0; t < threadsUsed; t++)
    {
        if(pThreadPrimeCounts[t] > 0)
        {
            memcpy(pLocalPrimes + copiedPrimeCount,
                   ppThreadPrimes[t],
                   pThreadPrimeCounts[t] * sizeof(unsigned long));
            copiedPrimeCount += pThreadPrimeCounts[t];
        }

        free(ppThreadPrimes[t]);
    }

    if(copiedPrimeCount != totalPrimeCount)
    {
        fprintf(stderr,
                "Rank %d: hybrid result flattening count mismatch.\n",
                my_rank);
        free(pLocalPrimes);
        free(pLocalSegmentCounts);
        free(ppThreadPrimes);
        free(pThreadPrimeCounts);
        free(pThreadErrors);
        MPI_Abort(MPI_COMM_WORLD, 1);
    }

    free(ppThreadPrimes);
    free(pThreadPrimeCounts);
    free(pThreadErrors);

    *ppLocalPrimes = pLocalPrimes;
    *pLocalPrimeCount = totalPrimeCount;
    *ppLocalSegmentCounts = pLocalSegmentCounts;
}

////////////////////////////////////////////////////////////////////////////
// StorePrimesInSegmentThread
////////////////////////////////////////////////////////////////////////////
int StorePrimesInSegmentThread(unsigned long low,
                               unsigned long segmentLength,
                               unsigned long *pBasePrimes,
                               int basePrimeCount,
                               unsigned char *pComposite,
                               unsigned long **ppThreadPrimes,
                               unsigned long *pThreadPrimeCount,
                               unsigned long *pPrimeCapacity,
                               unsigned long *pSegmentPrimeCount)
{
    unsigned long high;
    unsigned long p;
    unsigned long firstMultiple;
    unsigned long quotient;
    unsigned long remainder;
    unsigned long multiple;
    unsigned long index;
    unsigned long i;
    unsigned long segmentPrimeCount = 0;
    int k;

    memset(pComposite, 0, segmentLength * sizeof(unsigned char));
    high = low + (2 * segmentLength);

    for(k = 0; k < basePrimeCount; k++)
    {
        p = pBasePrimes[k];

        if(p > (high - 1) / p)
            break;

        if((p * p) >= low)
        {
            firstMultiple = p * p;
        }
        else
        {
            quotient = low / p;
            remainder = low % p;

            if(remainder != 0)
                quotient++;

            firstMultiple = quotient * p;
        }

        if((firstMultiple % 2) == 0)
            firstMultiple += p;

        for(multiple = firstMultiple;
            multiple < high;
            multiple += (2 * p))
        {
            index = (multiple - low) / 2;

            if(index < segmentLength)
                pComposite[index] = 1;
        }
    }

    for(i = 0; i < segmentLength; i++)
    {
        if(pComposite[i] == 0)
        {
            if(!EnsurePrimeCapacity(ppThreadPrimes,
                                    pPrimeCapacity,
                                    *pThreadPrimeCount + 1))
            {
                return 0;
            }

            (*ppThreadPrimes)[*pThreadPrimeCount] = low + (2 * i);
            (*pThreadPrimeCount)++;
            segmentPrimeCount++;
        }
    }

    *pSegmentPrimeCount = segmentPrimeCount;
    return 1;
}

////////////////////////////////////////////////////////////////////////////
// EnsurePrimeCapacity
////////////////////////////////////////////////////////////////////////////
int EnsurePrimeCapacity(unsigned long **ppPrimes,
                        unsigned long *pPrimeCapacity,
                        unsigned long requiredCapacity)
{
    unsigned long newCapacity;
    unsigned long *pNewPrimes;

    if(requiredCapacity <= *pPrimeCapacity)
        return 1;

    newCapacity = *pPrimeCapacity;

    while(newCapacity < requiredCapacity)
    {
        if(newCapacity > ULONG_MAX / 2)
            return 0;

        newCapacity *= 2;
    }

    if(newCapacity > ULONG_MAX / sizeof(unsigned long))
        return 0;

    pNewPrimes = (unsigned long*)realloc(*ppPrimes,
                                         newCapacity *
                                         sizeof(unsigned long));

    if(pNewPrimes == NULL)
        return 0;

    *ppPrimes = pNewPrimes;
    *pPrimeCapacity = newCapacity;

    return 1;
}

////////////////////////////////////////////////////////////////////////////
// WriteSortedPrimes
// For global block i:
//   owner rank    = i % p
//   local ordinal = i / p
////////////////////////////////////////////////////////////////////////////
int WriteSortedPrimes(char *pFilename,
                      unsigned long N,
                      unsigned long totalSegments,
                      int p,
                      unsigned long *pAllPrimes,
                      int *pPrimeCounts,
                      int *pPrimeDispls,
                      unsigned long *pAllSegmentCounts,
                      int *pSegmentDispls,
                      unsigned long totalPrimeCount)
{
    FILE *pFile;
    unsigned long segmentIndex;
    unsigned long localOrdinal;
    unsigned long segmentPrimeCount;
    unsigned long writtenCount = 0;
    unsigned long j;
    unsigned long bufferUsed = 0;
    unsigned long *pPrimeCursors = NULL;
    char *pOutputBuffer = NULL;
    int owner;
    int i;

    pFile = fopen(pFilename, "w");

    if(pFile == NULL)
    {
        perror(pFilename);
        return 0;
    }

    pPrimeCursors = (unsigned long*)malloc((unsigned long)p *
                                           sizeof(unsigned long));
    pOutputBuffer = (char*)malloc(OUTPUT_BUFFER_SIZE * sizeof(char));

    if(pPrimeCursors == NULL || pOutputBuffer == NULL)
    {
        free(pPrimeCursors);
        free(pOutputBuffer);
        fclose(pFile);
        return 0;
    }

    for(i = 0; i < p; i++)
        pPrimeCursors[i] = (unsigned long)pPrimeDispls[i];

    if(N > 2)
    {
        if(!AppendUnsignedLong(pFile, 2, pOutputBuffer, &bufferUsed))
        {
            free(pPrimeCursors);
            free(pOutputBuffer);
            fclose(pFile);
            return 0;
        }
        writtenCount++;
    }

    for(segmentIndex = 0; segmentIndex < totalSegments; segmentIndex++)
    {
        owner = (int)(segmentIndex % (unsigned long)p);
        localOrdinal = segmentIndex / (unsigned long)p;

        segmentPrimeCount =
            pAllSegmentCounts[(unsigned long)pSegmentDispls[owner] +
                              localOrdinal];

        for(j = 0; j < segmentPrimeCount; j++)
        {
            if(!AppendUnsignedLong(pFile,
                                   pAllPrimes[pPrimeCursors[owner] + j],
                                   pOutputBuffer,
                                   &bufferUsed))
            {
                free(pPrimeCursors);
                free(pOutputBuffer);
                fclose(pFile);
                return 0;
            }
        }

        pPrimeCursors[owner] += segmentPrimeCount;
        writtenCount += segmentPrimeCount;
    }

    if(!FlushOutputBuffer(pFile, pOutputBuffer, &bufferUsed))
    {
        free(pPrimeCursors);
        free(pOutputBuffer);
        fclose(pFile);
        return 0;
    }

    for(i = 0; i < p; i++)
    {
        if(pPrimeCursors[i] !=
           (unsigned long)pPrimeDispls[i] + (unsigned long)pPrimeCounts[i])
        {
            free(pPrimeCursors);
            free(pOutputBuffer);
            fclose(pFile);
            return 0;
        }
    }

    free(pPrimeCursors);
    free(pOutputBuffer);

    if(fclose(pFile) != 0)
        return 0;

    return (writtenCount == totalPrimeCount);
}

////////////////////////////////////////////////////////////////////////////
// FlushOutputBuffer
////////////////////////////////////////////////////////////////////////////
int FlushOutputBuffer(FILE *pFile,
                      char *pOutputBuffer,
                      unsigned long *pBufferUsed)
{
    size_t writtenBytes;

    if(*pBufferUsed == 0)
        return 1;

    writtenBytes = fwrite(pOutputBuffer,
                          sizeof(char),
                          (size_t)*pBufferUsed,
                          pFile);

    if(writtenBytes != (size_t)*pBufferUsed)
        return 0;

    *pBufferUsed = 0;
    return 1;
}

////////////////////////////////////////////////////////////////////////////
// AppendUnsignedLong
////////////////////////////////////////////////////////////////////////////
int AppendUnsignedLong(FILE *pFile,
                       unsigned long value,
                       char *pOutputBuffer,
                       unsigned long *pBufferUsed)
{
    char digits[32];
    int digitCount = 0;
    int i;

    do
    {
        digits[digitCount] = (char)('0' + (value % 10));
        digitCount++;
        value /= 10;
    }
    while(value > 0);

    if(OUTPUT_BUFFER_SIZE - *pBufferUsed <
       (unsigned long)digitCount + 1UL)
    {
        if(!FlushOutputBuffer(pFile, pOutputBuffer, pBufferUsed))
            return 0;
    }

    for(i = digitCount - 1; i >= 0; i--)
    {
        pOutputBuffer[*pBufferUsed] = digits[i];
        (*pBufferUsed)++;
    }

    pOutputBuffer[*pBufferUsed] = '\n';
    (*pBufferUsed)++;

    return 1;
}
