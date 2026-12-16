#include <dispatch/dispatch.h>
#include <mach/mach_time.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static double elapsed_ms(uint64_t t0, uint64_t t1) {
	static mach_timebase_info_data_t tb = {0, 0};
	if (tb.denom == 0) {
		if (mach_timebase_info(&tb) != KERN_SUCCESS || tb.denom == 0) {
			fprintf(stderr, "mach_timebase_info failed\n");
			abort();
		}
	}
	uint64_t dt = (t1 - t0) * tb.numer / tb.denom;
	return (double)dt / 1e6;
}

#define CHECK(cond, msg) do { \
	if (!(cond)) { \
		fprintf(stderr, "FAIL: %s (line %d)\n", (msg), __LINE__); \
		return 1; \
	} \
} while (0)

static int run_correctness_tests(void) {
	/* 1. dispatch_once */
	static dispatch_once_t once_tok = 0;
	static int once_cnt = 0;
	for (int i = 0; i < 64; i++) {
		dispatch_once(&once_tok, ^{
			once_cnt++;
		});
	}
	CHECK(once_cnt == 1, "dispatch_once count");

	/* 2. Serial queue ordering (async + barrier sync) */
	dispatch_queue_t q = dispatch_queue_create("org.darling.perf.serial", DISPATCH_QUEUE_SERIAL);
	CHECK(q != NULL, "dispatch_queue_create");
	__block int seq = 0;
	__block int ordered_ok = 1;
	for (int i = 0; i < 200; i++) {
		dispatch_async(q, ^{
			if (seq != i) {
				ordered_ok = 0;
			}
			seq++;
		});
	}
	dispatch_sync(q, ^{
		if (seq != 200) {
			ordered_ok = 0;
		}
	});
	CHECK(ordered_ok && seq == 200, "serial queue ordering");
	dispatch_release(q);

	/* 3. dispatch_group fan-out + semaphore coordination */
	dispatch_queue_t cq = dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0);
	dispatch_group_t grp = dispatch_group_create();
	dispatch_semaphore_t sem = dispatch_semaphore_create(1);
	__block int sum = 0;
	for (int i = 1; i <= 100; i++) {
		dispatch_group_async(grp, cq, ^{
			dispatch_semaphore_wait(sem, DISPATCH_TIME_FOREVER);
			sum += i;
			dispatch_semaphore_signal(sem);
		});
	}
	CHECK(dispatch_group_wait(grp, DISPATCH_TIME_FOREVER) == 0, "dispatch_group_wait");
	CHECK(sum == 5050, "dispatch_group + semaphore sum");
	dispatch_release(sem);
	dispatch_release(grp);

	/* 4. dispatch_apply */
	int slots[128];
	memset(slots, 0, sizeof(slots));
	int *slots_ptr = slots;
	dispatch_apply(128, cq, ^(size_t idx) {
		slots_ptr[idx] = (int)(idx * 2 + 1);
	});
	for (int i = 0; i < 128; i++) {
		CHECK(slots[i] == i * 2 + 1, "dispatch_apply slot value");
	}

	/* 5. dispatch_data concat & map */
	const char p1[] = "Hello, ";
	const char p2[] = "Darling!";
	dispatch_data_t d1 = dispatch_data_create(p1, sizeof(p1) - 1, NULL, DISPATCH_DATA_DESTRUCTOR_DEFAULT);
	dispatch_data_t d2 = dispatch_data_create(p2, sizeof(p2) - 1, NULL, DISPATCH_DATA_DESTRUCTOR_DEFAULT);
	dispatch_data_t d12 = dispatch_data_create_concat(d1, d2);
	const void *buf = NULL;
	size_t len = 0;
	dispatch_data_t mapped = dispatch_data_create_map(d12, &buf, &len);
	CHECK(len == 15 && buf != NULL && memcmp(buf, "Hello, Darling!", 15) == 0, "dispatch_data concat+map");
	dispatch_release(mapped);
	dispatch_release(d12);
	dispatch_release(d2);
	dispatch_release(d1);

	/* 6. dispatch_after short timer */
	dispatch_semaphore_t timer_sem = dispatch_semaphore_create(0);
	__block int fired = 0;
	dispatch_queue_t tq = dispatch_queue_create("org.darling.perf.after", DISPATCH_QUEUE_SERIAL);
	dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 5 * NSEC_PER_MSEC), tq, ^{
		fired = 1;
		dispatch_semaphore_signal(timer_sem);
	});
	long wr = dispatch_semaphore_wait(timer_sem, dispatch_time(DISPATCH_TIME_NOW, 5 * NSEC_PER_SEC));
	CHECK(wr == 0 && fired == 1, "dispatch_after timer");
	dispatch_release(timer_sem);
	dispatch_release(tq);

	printf("ALL_DISPATCH_TESTS_PASS\n");
	return 0;
}

static void run_benchmarks(void) {
	/* 1. Serial dispatch_sync */
	dispatch_queue_t sq = dispatch_queue_create("org.darling.bench.sync", DISPATCH_QUEUE_SERIAL);
	__block uint64_t acc = 0;
	uint64_t t0 = mach_absolute_time();
	for (uint64_t i = 0; i < 200000; i++) {
		dispatch_sync(sq, ^{
			acc += i;
		});
	}
	uint64_t t1 = mach_absolute_time();
	printf("BENCH_SERIAL_SYNC ms=%.2f acc=%llu\n", elapsed_ms(t0, t1), (unsigned long long)acc);

	/* 2. Serial dispatch_async + barrier sync */
	acc = 0;
	t0 = mach_absolute_time();
	for (uint64_t i = 0; i < 100000; i++) {
		dispatch_async(sq, ^{
			acc += i;
		});
	}
	dispatch_sync(sq, ^{});
	t1 = mach_absolute_time();
	printf("BENCH_SERIAL_ASYNC_DRAIN ms=%.2f acc=%llu\n", elapsed_ms(t0, t1), (unsigned long long)acc);
	dispatch_release(sq);

	/* 3. Semaphore uncontended signal/wait + concurrent group fan-out */
	dispatch_semaphore_t sem = dispatch_semaphore_create(1);
	t0 = mach_absolute_time();
	for (int i = 0; i < 50000; i++) {
		dispatch_semaphore_wait(sem, DISPATCH_TIME_FOREVER);
		dispatch_semaphore_signal(sem);
	}
	dispatch_queue_t cq = dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0);
	dispatch_group_t grp = dispatch_group_create();
	__block _Atomic(uint64_t) gsum = 0;
	for (int i = 0; i < 20000; i++) {
		dispatch_group_async(grp, cq, ^{
			gsum++;
		});
	}
	dispatch_group_wait(grp, DISPATCH_TIME_FOREVER);
	t1 = mach_absolute_time();
	printf("BENCH_SEMAPHORE_GROUP ms=%.2f sum=%llu\n", elapsed_ms(t0, t1), (unsigned long long)gsum);
	dispatch_release(grp);
	dispatch_release(sem);

	/* 4. dispatch_once fast path */
	static dispatch_once_t bench_once = 0;
	static int bench_init = 0;
	t0 = mach_absolute_time();
	acc = 0;
	for (int i = 0; i < 2000000; i++) {
		dispatch_once(&bench_once, ^{
			bench_init = 7;
		});
		acc += (uint64_t)bench_init;
	}
	t1 = mach_absolute_time();
	printf("BENCH_DISPATCH_ONCE ms=%.2f acc=%llu\n", elapsed_ms(t0, t1), (unsigned long long)acc);

	/* 5. dispatch_apply */
	static volatile uint64_t apply_buf[4096];
	t0 = mach_absolute_time();
	dispatch_apply(4096, cq, ^(size_t idx) {
		apply_buf[idx] = (uint64_t)idx * 3ULL;
	});
	t1 = mach_absolute_time();
	printf("BENCH_DISPATCH_APPLY ms=%.2f sample=%llu\n", elapsed_ms(t0, t1), (unsigned long long)apply_buf[4095]);
}

int main(int argc, char **argv) {
	if (run_correctness_tests() != 0) {
		return 1;
	}
	for (int i = 1; i < argc; i++) {
		if (strcmp(argv[i], "--bench") == 0) {
			run_benchmarks();
			break;
		}
	}
	return 0;
}
