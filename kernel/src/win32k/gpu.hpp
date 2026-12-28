#pragma once
#include "../../../driver/common/protocol.hpp"
#include "../nt.hpp"

namespace pn::win32k {

// What the driver for the phone's GPU (driver/umd) asks of the kernel.
NTSTATUS gpu_escape(::gpu::Escape& e);
bool gpu_viewer_left();  // what this program had on the GPU is gone with the browser that showed the desktop
void gpu_beat();         // the program waits for the display: returns later when it is too far ahead of who draws for it

}  // namespace pn::win32k
