// Build and run in a guest: clang -fblocks main-queue-many-waiters.c && ./a.out
// Many threads call dispatch_sync() on the main queue while the main thread is busy. Darling's __ulock_wait() can't tell
// for so many addresses whether others wait, and says 1. libdispatch must take that as a normal wake-up.
#include <dispatch/dispatch.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

enum { THREADS = 128, ROUNDS = 20 };
static atomic_int blocks, finished;

static void *caller(void *arg)
{
	for (int i = 0; i < ROUNDS; ++i) dispatch_sync(dispatch_get_main_queue(), ^{ atomic_fetch_add(&blocks, 1); });
	if (atomic_fetch_add(&finished, 1) == THREADS - 1) dispatch_async(dispatch_get_main_queue(), ^{
		int ok = atomic_load(&blocks) == THREADS * ROUNDS;
		printf("%s: %d of %d blocks ran\n", ok ? "PASS" : "FAIL", atomic_load(&blocks), THREADS * ROUNDS);
		fflush(stdout);
		_exit(!ok);
	});
	return NULL;
}

int main(void)
{
	for (int i = 0; i < THREADS; ++i) {
		pthread_t thread;
		if (pthread_create(&thread, NULL, caller, NULL) != 0) { puts("FAIL: pthread_create"); return 1; }
		pthread_detach(thread);
	}
	sleep(2); // until all of them wait
	dispatch_main();
}
