// Adds a line to C:\notes.txt, which has to be there, and runs until somebody ends it (tests/x64/goes_back.py).
#define EXPORTED static
#define STUBS "0x10000"
#include "services.h"
SERVICES
u32 entry(void) {
    static u16 path[] = L"\\??\\C:\\notes.txt";
    struct { u16 length, most; u32 pad; u16* text; } name = {sizeof path - 2, sizeof path, 0, path};
    struct { u32 length, pad; u64 root; void* name; u32 attributes, pad2; u64 descriptor, quality; } about = {48, 0, 0, &name, 0x40, 0, 0, 0};
    u64 file = 0, io[2];
    static const char line[] = "used\n";
    long long end = -1;  // FILE_WRITE_TO_END_OF_FILE
    // Append and synchronize; open what is there, without waiting for it.
    if (((u64(*)())(void*)NtCreateFile)(&file, 0x100004ull, &about, io, 0ull, 0ull, 3ull, 1ull, 0x20ull, 0ull, 0ull) == 0)
        ((u64(*)())(void*)NtWriteFile)(file, 0ull, 0ull, 0ull, io, line, sizeof line - 1ull, &end, 0ull);
    ((u64(*)())(void*)NtWaitForSingleObject)(~1ull, 0ull, 0ull);
    return 0;
}
