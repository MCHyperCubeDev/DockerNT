// No ARM64 breakpoint injection on native AMD64. A native debugger is pending.
#include "../../debug.hpp"
#include "../../log.hpp"
#include <cstdlib>
namespace pn {
void debug_image_mapped(const std::string&,u64){
    static bool reported=false;
    if(!reported && (std::getenv("POCKETNT_BREAK")||std::getenv("POCKETNT_HRTRACE"))){reported=true;logf("[x64] instruction breakpoint tracing is not implemented");}
}
bool debug_breakpoint(ucontext_t*){return false;}
}
