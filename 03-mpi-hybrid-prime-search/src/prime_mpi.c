////////////////////////////////////////////////////////////////////////////
// task1.c
// FIT3143 Lab 2 Task 1 - Prime Search using Open MPI
//
// Final design:
// - Odd-only segmented sieve.
// - SEGMENT_ODDS = 65536, selected by experiment.
// - Block-cyclic MPI workload distribution, selected by CAAS experiment.
// - Root reconstructs global block order, so no global qsort is required.
////////////////////////////////////////////////////////////////////////////

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <errno.h>
#include <limits.h>
#include <mpi.h>

#define SEGMENT_ODDS 65536UL
#define OUTPUT_BUFFER_SIZE (8UL * 1024UL * 1024UL)

unsigned long* GenerateBasePrimes(unsigned long limit, int *pOutCount);

void SearchBlockCyclic(unsigned long N,
                       unsigned long *pBasePrimes,
                       int basePrimeCount,
                       int my_rank,
                       int p,
                       unsigned long **ppLocalPrimes,
                       unsigned long *pLocalPrimeCount,
                       unsigned long **ppLocalSegmentCounts,
                       unsigned long *pLocalSegmentCount,
                       unsigned long *pTotalSegments);

unsigned long StorePrimesInSegment(unsigned long low,
                                   unsigned long segmentLength,
                                   unsigned long *pBasePrimes,
                                   int basePrimeCount,
                                   unsigned char *pComposite,
                                   unsigned long **ppLocalPrimes,
                                   unsigned long *pLocalPrimeCount,
                                   unsigned long *pPrimeCapacity);

int EnsurePrimeCapacity(unsigned long **ppLocalPrimes,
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

    MPI_Init(&argc, &argv);
    MPI_Comm_rank(MPI_COMM_WORLD, &my_rank);
    MPI_Comm_size(MPI_COMM_WORLD, &p);

    // End-to-end timer. Algorithmic communication and file writing are included.
    overallStart = MPI_Wtime();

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

    // Generate odd base primes <= sqrt(N - 1) once at root.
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
            printf("Error: failed to generate base primes.\n");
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
            printf("Rank %d: memory allocation failed for base primes.\n",
                   my_rank);
            MPI_Abort(MPI_COMM_WORLD, 1);
        }
    }

    if(basePrimeCount > 0)
    {
        MPI_Bcast(pBasePrimes, basePrimeCount, MPI_UNSIGNED_LONG,
                  root, MPI_COMM_WORLD);
    }

    // Align the component search timer. The barrier remains inside overall time.
    MPI_Barrier(MPI_COMM_WORLD);
    searchStart = MPI_Wtime();

    SearchBlockCyclic(N,
                      pBasePrimes,
                      basePrimeCount,
                      my_rank,
                      p,
                      &pLocalPrimes,
                      &localPrimeCount,
                      &pLocalSegmentCounts,
                      &localSegmentCount,
                      &totalSegments);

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
            printf("Error: root memory allocation failed for result counts.\n");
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
            printf("Error: root memory allocation failed for gather metadata.\n");
            MPI_Abort(MPI_COMM_WORLD, 1);
        }

        for(i = 0; i < p; i++)
        {
            if(pAllPrimeCountsUL[i] > (unsigned long)INT_MAX ||
               pAllSegmentCountsUL[i] > (unsigned long)INT_MAX ||
               primeDispl > (unsigned long)INT_MAX ||
               segmentDispl > (unsigned long)INT_MAX)
            {
                printf("Error: result is too large for MPI_Gatherv int counts.\n");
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
            printf("Error: gathered result exceeds MPI_Gatherv range.\n");
            MPI_Abort(MPI_COMM_WORLD, 1);
        }

        if(segmentDispl != totalSegments)
        {
            printf("Error: segment metadata does not cover all segments.\n");
            MPI_Abort(MPI_COMM_WORLD, 1);
        }

        totalLocalPrimeCount = primeDispl;

        if(totalLocalPrimeCount > 0)
        {
            pAllPrimes = (unsigned long*)malloc(totalLocalPrimeCount *
                                                sizeof(unsigned long));

            if(pAllPrimes == NULL)
            {
                printf("Error: root memory allocation failed for gathered primes.\n");
                MPI_Abort(MPI_COMM_WORLD, 1);
            }
        }

        if(totalSegments > 0)
        {
            pAllSegmentCounts =
                (unsigned long*)malloc(totalSegments * sizeof(unsigned long));

            if(pAllSegmentCounts == NULL)
            {
                printf("Error: root memory allocation failed for segment metadata.\n");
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

    // The root writes blocks in global block order:
    // B0, B1, B2, ... even though the computation was block-cyclic.
    if(my_rank == root)
    {
        totalPrimeCount = totalLocalPrimeCount;
        if(N > 2)
            totalPrimeCount++;

        writeStart = MPI_Wtime();

        if(!WriteSortedPrimes("MPI_Primes.txt",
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
            printf("Error: failed to write MPI_Primes.txt.\n");
            MPI_Abort(MPI_COMM_WORLD, 1);
        }

        writeEnd = MPI_Wtime();
        fileWriteTime = writeEnd - writeStart;
    }

    overallEnd = MPI_Wtime();
    localOverallTime = overallEnd - overallStart;

    // These reductions are timing instrumentation only and occur after the
    // measured algorithmic interval.
    MPI_Reduce(&localOverallTime, &overallTime, 1, MPI_DOUBLE, MPI_MAX,
               root, MPI_COMM_WORLD);

    MPI_Reduce(&localSearchTime, &maximumSearchTime, 1, MPI_DOUBLE, MPI_MAX,
               root, MPI_COMM_WORLD);

    MPI_Reduce(&localCollectionTime, &maximumCollectionTime, 1, MPI_DOUBLE,
               MPI_MAX, root, MPI_COMM_WORLD);

    if(my_rank == root)
    {
        printf("Prime search complete.\n");
        printf("N: %lu\n", N);
        printf("MPI processes: %d\n", p);
        printf("Workload method: Block-Cyclic\n");
        printf("Segment size (odd candidates): %lu\n", SEGMENT_ODDS);
        printf("Prime count: %lu\n", totalPrimeCount);
        printf("Base-prime time (s): %lf\n", basePrimeTime);
        printf("Maximum parallel search time (s): %lf\n", maximumSearchTime);
        printf("Maximum result collection time (s): %lf\n",
               maximumCollectionTime);
        printf("Prime file write time (s): %lf\n", fileWriteTime);
        printf("Overall time (s): %lf\n", overallTime);
        printf("Output file: MPI_Primes.txt\n");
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
// SearchBlockCyclic
// Block i belongs to rank (i mod p). Each rank stores:
//   1) its local sorted prime list, and
//   2) the number of primes found in each local block.
////////////////////////////////////////////////////////////////////////////
void SearchBlockCyclic(unsigned long N,
                       unsigned long *pBasePrimes,
                       int basePrimeCount,
                       int my_rank,
                       int p,
                       unsigned long **ppLocalPrimes,
                       unsigned long *pLocalPrimeCount,
                       unsigned long **ppLocalSegmentCounts,
                       unsigned long *pLocalSegmentCount,
                       unsigned long *pTotalSegments)
{
    unsigned long totalOdds;
    unsigned long totalSegments;
    unsigned long localSegmentCount;
    unsigned long localSegmentIndex = 0;
    unsigned long segmentIndex;
    unsigned long globalStartIndex;
    unsigned long segmentLength;
    unsigned long low;
    unsigned long primeCapacity = SEGMENT_ODDS;

    unsigned char *pComposite = NULL;
    unsigned long *pLocalPrimes = NULL;
    unsigned long *pLocalSegmentCounts = NULL;

    *ppLocalPrimes = NULL;
    *pLocalPrimeCount = 0;
    *ppLocalSegmentCounts = NULL;
    *pLocalSegmentCount = 0;
    *pTotalSegments = 0;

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

    pComposite = (unsigned char*)malloc(SEGMENT_ODDS *
                                        sizeof(unsigned char));

    if(pComposite == NULL)
    {
        printf("Rank %d: memory allocation failed for segmented sieve.\n",
               my_rank);
        MPI_Abort(MPI_COMM_WORLD, 1);
    }

    if(localSegmentCount > 0)
    {
        pLocalSegmentCounts =
            (unsigned long*)malloc(localSegmentCount * sizeof(unsigned long));

        pLocalPrimes = (unsigned long*)malloc(primeCapacity *
                                              sizeof(unsigned long));

        if(pLocalSegmentCounts == NULL || pLocalPrimes == NULL)
        {
            printf("Rank %d: memory allocation failed for local results.\n",
                   my_rank);
            free(pComposite);
            free(pLocalSegmentCounts);
            free(pLocalPrimes);
            MPI_Abort(MPI_COMM_WORLD, 1);
        }
    }

    for(segmentIndex = (unsigned long)my_rank;
        segmentIndex < totalSegments;
        segmentIndex += (unsigned long)p)
    {
        globalStartIndex = segmentIndex * SEGMENT_ODDS;

        segmentLength = totalOdds - globalStartIndex;
        if(segmentLength > SEGMENT_ODDS)
            segmentLength = SEGMENT_ODDS;

        low = 3 + (2 * globalStartIndex);

        pLocalSegmentCounts[localSegmentIndex] =
            StorePrimesInSegment(low,
                                 segmentLength,
                                 pBasePrimes,
                                 basePrimeCount,
                                 pComposite,
                                 &pLocalPrimes,
                                 pLocalPrimeCount,
                                 &primeCapacity);

        localSegmentIndex++;
    }

    free(pComposite);

    *ppLocalPrimes = pLocalPrimes;
    *ppLocalSegmentCounts = pLocalSegmentCounts;
}

////////////////////////////////////////////////////////////////////////////
// StorePrimesInSegment
////////////////////////////////////////////////////////////////////////////
unsigned long StorePrimesInSegment(unsigned long low,
                                   unsigned long segmentLength,
                                   unsigned long *pBasePrimes,
                                   int basePrimeCount,
                                   unsigned char *pComposite,
                                   unsigned long **ppLocalPrimes,
                                   unsigned long *pLocalPrimeCount,
                                   unsigned long *pPrimeCapacity)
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

        // If p*p >= high, larger base primes are not required for this block.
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
            if(!EnsurePrimeCapacity(ppLocalPrimes,
                                    pPrimeCapacity,
                                    *pLocalPrimeCount + 1))
            {
                printf("Error: memory allocation failed while storing primes.\n");
                MPI_Abort(MPI_COMM_WORLD, 1);
            }

            (*ppLocalPrimes)[*pLocalPrimeCount] = low + (2 * i);
            (*pLocalPrimeCount)++;
            segmentPrimeCount++;
        }
    }

    return segmentPrimeCount;
}

////////////////////////////////////////////////////////////////////////////
// EnsurePrimeCapacity
////////////////////////////////////////////////////////////////////////////
int EnsurePrimeCapacity(unsigned long **ppLocalPrimes,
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

    pNewPrimes = (unsigned long*)realloc(*ppLocalPrimes,
                                         newCapacity *
                                         sizeof(unsigned long));

    if(pNewPrimes == NULL)
        return 0;

    *ppLocalPrimes = pNewPrimes;
    *pPrimeCapacity = newCapacity;

    return 1;
}

////////////////////////////////////////////////////////////////////////////
// WriteSortedPrimes
// For global block i:
//   owner rank    = i % p
//   local ordinal = i / p
//
// The root writes each gathered block slice in global block order.
// This keeps the final result sorted without qsort.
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
        return 0;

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
// Writes one large block of already-formatted text to reduce per-prime
// stdio overhead.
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
// Converts one unsigned long to decimal text and appends it to the large
// output buffer. The root still performs the final file write, but avoids
// millions of individual fprintf() formatting calls.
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
