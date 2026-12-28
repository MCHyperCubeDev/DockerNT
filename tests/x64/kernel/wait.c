// Runs until somebody ends it (many.py).
#define EXPORTED static
#define STUBS "0x10000"
#include "services.h"
SERVICES
u32 entry(void) {
    ((u64(*)())(void*)NtWaitForSingleObject)(~1ull, 0ull, 0ull);
    return 0;
}
