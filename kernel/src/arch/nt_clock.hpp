// Architecture-independent NT time conversion, shared by the original kernel
// and native AMD64 execution tests. NT time is in 100 ns units since 1601.
#pragma once
#include <cstdint>
#include <time.h>
namespace pn::arch {
inline constexpr std::uint64_t kEpochDelta100ns=116444736000000000ull;
inline std::uint64_t clock_100ns(clockid_t clock) {
    timespec t{};
    if(clock_gettime(clock,&t)!=0)return 0;
    return static_cast<std::uint64_t>(t.tv_sec)*10000000ull+t.tv_nsec/100;
}
inline std::uint64_t system_time_100ns(){return clock_100ns(CLOCK_REALTIME)+kEpochDelta100ns;}
}
