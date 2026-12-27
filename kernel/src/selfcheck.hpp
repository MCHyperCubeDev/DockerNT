#pragma once

namespace pn {

// Writes to stdout what of the things the kernel needs this Linux has. DIR is where the root is or will be. Returns main's result.
int selfcheck(const char* dir);

}  // namespace pn
