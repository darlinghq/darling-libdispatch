/*
 * Checks that a global queue never stops running its work. Threads queue
 * short items in small bursts and wait for them, so the queue keeps switching
 * between empty and busy. A lost worker request leaves the queue stuck for
 * good: fails when nothing runs for 5 seconds although items are queued.
 *
 * Usage: global-queue-lost-wakeup [seconds] [threads]
 */
#include <dispatch/dispatch.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

#define STUCK_SECONDS 5

struct burst {
	_Atomic int left;
	unsigned work;
};

static _Atomic unsigned long queued, ran;
static dispatch_queue_t queue;

static void spin(unsigned n)
{
	for (volatile unsigned i = 0; i < n; i++) {}
}

static void run_item(void *context)
{
	struct burst *burst = context;

	spin(burst->work);
	atomic_fetch_add(&ran, 1);
	atomic_fetch_sub(&burst->left, 1);
}

static void *producer(void *arg)
{
	unsigned seed = (unsigned)(uintptr_t)arg;
	struct burst burst;

	for (;;) {
		int count = 1 + rand_r(&seed) % 4;

		burst.work = rand_r(&seed) % 2000;
		atomic_store(&burst.left, count);
		for (int i = 0; i < count; i++) {
			atomic_fetch_add(&queued, 1);
			dispatch_async_f(queue, &burst, run_item);
			if (rand_r(&seed) % 2) spin(rand_r(&seed) % 500);
		}
		for (unsigned polls = 0; atomic_load(&burst.left) > 0; polls++) {
			if (polls > 200) usleep(50);
		}
		if (rand_r(&seed) % 8 == 0) usleep(rand_r(&seed) % 300);
	}
}

int main(int argc, char **argv)
{
	int seconds = argc > 1 ? atoi(argv[1]) : 60;
	int threads = argc > 2 ? atoi(argv[2]) : 12;
	unsigned long last = 0;
	int idle = 0;

	queue = dispatch_get_global_queue(QOS_CLASS_DEFAULT, 0);
	for (int i = 1; i <= threads; i++) {
		pthread_t thread;
		if (pthread_create(&thread, NULL, producer, (void *)(uintptr_t)i)) {
			printf("FAIL could not create a thread\n");
			return 2;
		}
	}

	// Past the end, wait until a queue that looks idle has moved or is stuck.
	for (int second = 1; second <= seconds || idle; second++) {
		sleep(1);
		unsigned long now = ran;
		idle = now == last && queued != now ? idle + 1 : 0;
		last = now;
		if (idle == STUCK_SECONDS) {
			printf("FAIL queue stuck: %lu items queued, %lu ran\n",
					(unsigned long)queued, now);
			return 1;
		}
	}
	if (last == 0) {
		printf("FAIL no items ran\n");
		return 1;
	}
	printf("PASS %lu items ran in %d seconds\n", last, seconds);
	return 0;
}
