#include <stdio.h>
#include <stdlib.h>
#include <stdbool.h>
#include <time.h>
#include <pthread.h> 
#include <string.h>

#define ll long long    // this is required because i*i when i is 10,000,000 it will overflow if using long
/*
long long: -9,223,372,036,854,775,808 to 9,223,372,036,854,775,807
long: -2,147,483,648 to 2,147,483,647
*/
#define NUM_THREADS 30
#define max(a, b) (((a) > (b)) ? (a) : (b))

ll n;

void save_primes(const char *path, const ll *primes, ll count);
void print_primes(const ll *primes, ll count);
bool is_prime(ll k);
void *ThreadFuncStaticEnd(void *pArg); 
void *ThreadFuncStaticDistribute(void *pArg);
int compare_ll(const void *a, const void *b);

struct threadData {
    int threadNum;
    ll *local_primes;
    ll local_count;
};

int main() {
    ll row = 0;
    ll *pPrimes;

    // structure 
	struct timespec start, end, startComp, endComp; 
	double time_taken; 

    pthread_t tid[NUM_THREADS];
	struct threadData td[NUM_THREADS];


    printf("Please enter a number: ");
    scanf("%lld", &n);
    
    // Get current clock time.
	clock_gettime(CLOCK_MONOTONIC, &start); 

    // size is until n - 1 and task requires prime less than n so no need + 1
    pPrimes = (ll*)malloc(n * sizeof(ll)); // Heap array
    
    clock_gettime(CLOCK_MONOTONIC, &startComp); 

    // ignore 0 & 1 they are not prime
    if (n > 2) {
        pPrimes[row++] = 2;
    } else {
        // Get the clock current time again
        // Subtract end from start to get the CPU time used.
        clock_gettime(CLOCK_MONOTONIC, &endComp); 
        time_taken = (endComp.tv_sec - startComp.tv_sec) * 1e9; 
            time_taken = (time_taken + (endComp.tv_nsec - startComp.tv_nsec)) * 1e-9; 
        printf("Cell product complete - Computational time only(s): %lf\n", time_taken); // portion of the computing time of ts

        free(pPrimes);

        // Get the clock current time again
        // Subtract end from start to get the CPU time used.
        clock_gettime(CLOCK_MONOTONIC, &end); 
        time_taken = (end.tv_sec - start.tv_sec) * 1e9; 
            time_taken = (time_taken + (end.tv_nsec - start.tv_nsec)) * 1e-9; 
        printf("Overall time (Including read, product and write)(s): %lf\n", time_taken);	// ts

        return 0;
    }
    
    int i;
    ll j;
    // Fork		
	for (i = 0; i < NUM_THREADS; i++)
	{
        td[i].threadNum = i;
        td[i].local_count = 0;
		pthread_create(&tid[i], 0, ThreadFuncStaticDistribute, &td[i]);
	}
	
	// Join
	for(i = 0; i < NUM_THREADS; i++)
	{
        pthread_join(tid[i], NULL);

        for(j = 0; j < td[i].local_count; j++) {
            pPrimes[row++] = td[i].local_primes[j];
        }
        
        free(td[i].local_primes);
	}

    qsort(pPrimes, row, sizeof(ll), compare_ll);

    // Get the clock current time again
	// Subtract end from start to get the CPU time used.
	clock_gettime(CLOCK_MONOTONIC, &endComp); 
	time_taken = (endComp.tv_sec - startComp.tv_sec) * 1e9; 
    	time_taken = (time_taken + (endComp.tv_nsec - startComp.tv_nsec)) * 1e-9; 
	printf("Cell product complete - Computational time only(s): %lf\n", time_taken); // portion of the computing time of ts


    if (n < 100) {
        print_primes(pPrimes, row);
    } else {
        save_primes("Prime.txt", pPrimes, row);
    }
	free(pPrimes);


    // Get the clock current time again
	// Subtract end from start to get the CPU time used.
	clock_gettime(CLOCK_MONOTONIC, &end); 
	time_taken = (end.tv_sec - start.tv_sec) * 1e9; 
    	time_taken = (time_taken + (end.tv_nsec - start.tv_nsec)) * 1e-9; 
	printf("Overall time (Including read, product and write)(s): %lf\n", time_taken);	// ts

    return 0;
}

int compare_ll(const void *a, const void *b) {
    ll arg1 = *(const ll*)a;
    ll arg2 = *(const ll*)b;
    if (arg1 < arg2) return -1;
    if (arg1 > arg2) return 1;
    return 0;
}

// void *ThreadFuncStaticEnd(void *pArg) {
//     ll i, skip = 3;
//     struct threadData *data = (struct threadData*) pArg;
//     // printf("Thread ID: %lld\n", data->threadNum);


//     ll rpt = (n - skip) / NUM_THREADS;     // repeat
//     ll rptr = (n - skip) % NUM_THREADS;    // repeat remainder

//     ll sp = data->threadNum * rpt + skip;
//     ll ep = sp + rpt;


//     if(data->threadNum == NUM_THREADS - 1)
//         ep += rptr;

//     data->local_primes = (ll*) malloc (max(1, (ep - sp)) * sizeof(ll));

//     // make sure starting from odd
//     if (sp % 2 == 0) sp++;

//     for(i = sp; ep > i; i+=2) {
//         if(is_prime(i)) {
//             // return 0 then +1
//             data->local_primes[data->local_count++] = i;
//         }
//     }
// }

void *ThreadFuncStaticDistribute(void *pArg) {
    ll i, skip = 3;
    struct threadData *data = (struct threadData*) pArg;
    // printf("Thread ID: %lld\n", data->threadNum);


    ll rpt = (n - skip) / NUM_THREADS;     // repeat
    ll rptr = (n - skip) % NUM_THREADS;    // repeat remainder

    ll threshold = NUM_THREADS - rptr;

    ll sp_shift = max(0, data->threadNum - threshold);
    ll ep_shift = (data->threadNum >= threshold ? 1 : 0);

    ll sp = data->threadNum * rpt + skip + sp_shift;
    ll ep = sp + rpt + ep_shift;



    data->local_primes = (ll*) malloc (max(1, (ep - sp)) * sizeof(ll));

    // make sure starting from odd
    if (sp % 2 == 0) sp++;

    for(i = sp; ep > i; i+=2) {
        if(is_prime(i)) {
            // return 0 then +1
            data->local_primes[data->local_count++] = i;
        }
    }
}


/* Print the primes on one line, comma-separated (used when n < 100). */
void print_primes(const ll *primes, ll count)
{
    for (ll i = 0; i < count; i++)
        printf("%s%lld", i ? ", " : "", primes[i]);
    putchar('\n');
}

/* Write the prime count, then one prime per line (used when n >= 100). */
void save_primes(const char *path, const ll *primes, ll count)
{
    FILE *fp = fopen(path, "w");
    if (!fp) { perror(path); return; }
    fprintf(fp, "%lld\n", count);
    for (ll i = 0; i < count; i++)
        fprintf(fp, "%lld\n", primes[i]);
    fclose(fp);
}

bool is_prime(ll k){
    // if (k < 2) return false; // for loop will not pass k < 2 to this function
    ll i;
    /*
    if k != prime -> m * n = k
    if m > sqrt(k) then n < sqrt(k) means not prime ie: 7 * 5 = 35 (sqrt(35) = 5.9)
    if m*m > k then n*n < k
    search from 2*2 until i*i <= k 
    because if i*i <= k still not found means both factor is > k which is impossible 
    so if not found is prime
    */
    for(i = 2; i * i <= k; i++) {
        if(k % i == 0) return false;
    }

    return true;
}