#pragma once
#include "../../../driver/common/protocol.hpp"
#include "../nt.hpp"

namespace pn::win32k {

// What the driver for the phone's GPU (driver/umd) asks of the kernel.
NTSTATUS gpu_escape(::gpu::Escape& e);
bool gpu_viewer_left();  // what this program had on the GPU is gone with the browser that showed the desktop

}  // namespace pn::win32k
