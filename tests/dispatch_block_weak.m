#include <Block.h>
#include <objc/objc-internal.h>
#include <bsdtests.h>

#include "dispatch_test.h"

int
main(int argc, char **argv)
{
	(void)argv;
	dispatch_test_start("Destroying a heap block clears its weak references");

	int (^block)(void) = Block_copy(^{ return argc; });
	id weak = nil;
	objc_storeWeak(&weak, (id)block);
	test_ptr("the live heap block is registered", weak, block);
	Block_release(block);

	test_ptr_null("disposing the heap block clears the slot", weak);
	objc_destroyWeak(&weak);
	test_stop();
	return 0;
}
