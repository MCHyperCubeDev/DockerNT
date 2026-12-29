// What programs draw, as commands: a rectangle in one colour, characters, a part that moves. The browser can carry them out
// itself (web/native/pictures.cpp), which takes less than the pixels. They are only written down while a display wants them.
//
// Nothing depends on them being right or complete: pictures go on being what counts, and what the commands do not say, or say
// wrongly, is sent as pixels. So whatever is hard to say is left out here.
//
// What is drawn into a program's bitmap is kept with that (Bitmap::drawn), and goes to the window with the bitmap. What is
// drawn into windows waits in the session's memory until the host has composed the picture with it (host.cpp).
//
// Each is a number of 32-bit words: how many, which command, the window or 0, left, top, right, bottom of what it changes, two
// more, and for text three for each character: the glyph's number, where the pen is, and the baseline.
#pragma once
#include "draw.hpp"

namespace pn::win32k {

enum DrawnKind : u32 {
    DRAWN_FILL = 1,  // the colour, 0
    DRAWN_TEXT = 2,  // the colour, how many characters
    DRAWN_COPY = 3,  // how far it has come, across and down
    DRAWN_GLYPH = 4,  // only to the display: its number and size (width, height << 16); then left, top; then its alpha, a byte each
};
constexpr u32 kDrawnHead = 9;

struct DrawnLetter {
    const Glyph* glyph;
    i32 x, baseline;
};

bool commands_wanted();
void want_commands(bool wanted);  // the host

// Of a part of the DC's surface that has been drawn, where its clip region let it.
void drew_fill(Dc& d, const Rect& r, u32 pixel);
void drew_text(Dc& d, const std::vector<DrawnLetter>& letters, u32 pixel);
void drew_copy(Dc& d, const Rect& to, i32 dx, i32 dy);  // from the same surface
void drew_copy(Window* top, const Rect& to, i32 dx, i32 dy);  // on its surface
void drew_bitmap(Dc& d, const Rect& to, Bitmap& from, i32 x, i32 y);  // as it is; (x, y) of it is at the corner of `to`

// For the host, under the UserGuard: all that waits, in its order; and a glyph by its number, null when that has gone.
void take_commands(std::vector<u32>& all);
struct ToldGlyph {
    i32 width, height, left, top;
    const u8* alpha;
};
bool told_glyph(u32 number, ToldGlyph& g);

}  // namespace pn::win32k
