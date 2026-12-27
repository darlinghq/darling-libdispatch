/*
 * Copyright (c) 2008-2013 Apple Inc. All rights reserved.
 *
 * @APPLE_APACHE_LICENSE_HEADER_START@
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 *
 * @APPLE_APACHE_LICENSE_HEADER_END@
 */

/*
 * Thread QoS overrides for the Swift concurrency runtime
 * (private/swift_concurrency_private.h), for builds without pthread workqueue
 * QoS. Apple's versions in queue.c need it. Without it no thread can be
 * overridden, so these report what the Swift runtime assumes on systems that
 * lack the calls (its DispatchShims.h fallback): cannot override, nothing
 * applied, status 0. The lock override start reports why it did not override.
 */

#include "internal.h"
#include "swift_concurrency_private.h"

#if !HAVE_PTHREAD_WORKQUEUE_QOS

dispatch_thread_override_info_s
dispatch_thread_get_current_override_qos_floor(void)
{
	dispatch_thread_override_info_s override_info = {0};
	return override_info;
}

int
dispatch_thread_override_self(qos_class_t override_qos)
{
	(void)override_qos;
	return 0;
}

int
dispatch_lock_override_start_with_debounce(dispatch_lock_t *lock_addr,
		dispatch_tid_t expected_thread, qos_class_t override_to_apply)
{
	// QUIRK: without workqueue QoS no thread can be overridden. Black-box
	// observation on macOS 26.7.3 (tier 2, MAC-EVIDENCE.md): the call
	// returns ESRCH (and sets errno) when the lock's owner is not the
	// expected thread, and EPERM when the owner matches a thread that
	// cannot be overridden (the main thread). Both are reproduced here
	// because every thread is non-overridable in this build.
	// Test: tests/dispatch-swift-concurrency-spis.c (lock owner checks)
	(void)override_to_apply;
	if (!_dispatch_lock_is_locked_by(os_atomic_load(lock_addr, relaxed),
			expected_thread)) {
		errno = ESRCH;
		return ESRCH;
	}
	errno = EPERM;
	return EPERM;
}

int
dispatch_lock_override_end(qos_class_t override_to_end)
{
	(void)override_to_end;
	return 0;
}

#endif // !HAVE_PTHREAD_WORKQUEUE_QOS
