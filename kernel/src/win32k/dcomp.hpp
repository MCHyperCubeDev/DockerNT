// What Direct3D's presents and DirectComposition's visuals share: surfaces (dcomp.cpp).
#pragma once
#include <chrono>
#include <memory>
#include <vector>

#include "../nt.hpp"
#include "gdi.hpp"

namespace pn::win32k {

// A picture a composition surface shows.
struct Frame {
    i32 width = 0, height = 0;
    std::vector<u32> pixels;             // B8G8R8A8, colours multiplied by alpha
    std::shared_ptr<const void> source;  // instead of a copy: what keeps `live` in place
    const u8* live = nullptr;
    u32 pitch = 0;
    bool opaque = false;  // alpha is to be ignored
    // Or the browser has the picture, and here are no pixels: whose it is, which one, and what is new in it (nothing: all).
    u32 gpu = 0, picture = 0, serial = 0;
    u32 surface = 0;  // what it was shown on
    std::vector<Rect> parts;
    const u32* row(i32 y) const { return live ? reinterpret_cast<const u32*>(live + size_t(y) * pitch) : pixels.data() + size_t(y) * width; }
};

// A swap chain without a window presented to the surface with that handle.
bool show_frame(u64 surface, std::shared_ptr<Frame> f);
void frame_shown(u64 surface);  // the swap chain of this surface may draw the next one
std::shared_ptr<Frame> shown_frame(u64 surface);  // the last one, or null
// Whether there is, instead of pixels, what the browser has kept (dxgk.cpp), and not what `f` says already; then it says so.
bool find_kept(Frame& f, const u8* memory, u32 pitch);
// The display shows as many pictures a second as the user's, up to 120, by the clock: there is no other sign of the real one here.
u64 picture_time();
inline u64 display_clock() { return u64(std::chrono::steady_clock::now().time_since_epoch().count()); }  // in nanoseconds

}  // namespace pn::win32k
