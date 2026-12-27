// Runs until somebody ends it (many.py).
#define EXPORTED static
#include "services.h"
SERVICES
u32 entry(void) {
    ((u64(*)())(void*)NtWaitForSingleObject)(~1ull, 0ull, 0ull);
    return 0;
}
