/*
 * Checks that dispatch_get_global_queue accepts the cooperative-pool flag
 * (0x4) used by current macOS clients, returns a queue of its own for the QOS
 * class that still runs blocks after an extra dispatch_release, and still
 * rejects unknown flags and the overcommit|cooperative combination.
 */
#include <dispatch/dispatch.h>
#include <stdio.h>

// DISPATCH_QUEUE_COOPERATIVE from private/queue_private.h; the installed
// headers this probe is built against may predate it.
#define COOPERATIVE 0x4
#define OVERCOMMIT 0x2

static int failures;

static void check(int ok, const char *what)
{
	printf("%s %s\n", ok ? "PASS" : "FAIL", what);
	if (!ok) failures++;
}

int main(void)
{
	static const struct { qos_class_t qos; const char *name; } classes[] = {
		{ QOS_CLASS_USER_INITIATED, "user-initiated" },
		{ QOS_CLASS_DEFAULT, "default" },
		{ QOS_CLASS_UTILITY, "utility" },
		{ QOS_CLASS_BACKGROUND, "background" },
	};
	char buf[96];
	setvbuf(stdout, NULL, _IOLBF, 0);
	for (unsigned i = 0; i < sizeof(classes) / sizeof(classes[0]); i++) {
		dispatch_queue_t q = dispatch_get_global_queue(classes[i].qos, COOPERATIVE);
		snprintf(buf, sizeof(buf), "%s: cooperative queue is non-NULL", classes[i].name);
		check(q != NULL, buf);
		snprintf(buf, sizeof(buf), "%s: cooperative queue differs from flags 0 queue", classes[i].name);
		check(q != dispatch_get_global_queue(classes[i].qos, 0), buf);
		long timedout = 1;
		if (q) {
			// no effect on a global queue
			dispatch_release(q);
			dispatch_release(q);
			dispatch_semaphore_t sema = dispatch_semaphore_create(0);
			dispatch_async(q, ^{ dispatch_semaphore_signal(sema); });
			timedout = dispatch_semaphore_wait(sema,
					dispatch_time(DISPATCH_TIME_NOW, 5 * NSEC_PER_SEC));
		}
		snprintf(buf, sizeof(buf), "%s: async block on cooperative queue runs", classes[i].name);
		check(q != NULL && !timedout, buf);
	}
	check(dispatch_get_global_queue(QOS_CLASS_DEFAULT, OVERCOMMIT | COOPERATIVE) == NULL,
			"overcommit|cooperative is rejected");
	check(dispatch_get_global_queue(QOS_CLASS_DEFAULT, 0x8) == NULL,
			"unknown flag 0x8 is rejected");
	check(dispatch_get_global_queue(QOS_CLASS_DEFAULT, 0) != NULL, "flags 0 still accepted");
	check(dispatch_get_global_queue(QOS_CLASS_DEFAULT, OVERCOMMIT) != NULL,
			"overcommit still accepted");
	if (failures) {
		printf("FAILED %d checks\n", failures);
		return 1;
	}
	return 0;
}
