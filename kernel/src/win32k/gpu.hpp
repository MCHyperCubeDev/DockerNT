#pragma once
#include "../../../driver/common/protocol.hpp"
#include "../nt.hpp"

namespace pn::win32k {

// What the driver for the phone's GPU (driver/umd) asks of the kernel.
NTSTATUS gpu_escape(::gpu::Escape& e);
bool gpu_viewer_left();  // what this program had on the GPU is gone with the browser that showed the desktop
bool gpu_beat();         // the program waits for the display: returns later, and true, when it is too far ahead of who draws for it
// The number of what was submitted last, whether the GPU has finished a submission (or is gone), and a wait for that.
u32 gpu_submitted();
bool gpu_done(u32 serial);
void gpu_wait(u32 serial);

}  // namespace pn::win32k
