// ARMv8.0 instruction emulation is not applicable to native AMD64.
#include "../../oldcpu.hpp"
namespace pn {
bool old_cpu(){return false;}
unsigned long processor_features(){return 0;}
bool run_atomic(ucontext_t*){return false;}
bool atomic_only_reads(u32){return false;}
void take_atomics_away(void*,size_t){}
}
