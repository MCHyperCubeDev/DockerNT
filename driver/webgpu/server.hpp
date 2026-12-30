// The parts of pntgpu for a computer: what the Direct3D driver of a Windows process (driver/umd) asks for is drawn by the
// browser that shows the desktop, with WebGPU.
#pragma once
#include <cstdarg>
#include <cstddef>
#include <string>
#include <vector>

#include "../common/protocol.hpp"

namespace web {

using namespace gpu;

void log(const char* f, ...) __attribute__((format(printf, 1, 2)));
[[noreturn]] void die(const char* why);
inline bool g_verbose = false;

inline Header* g_header;

// Memory that the program sees too. `sent` is what the browser has of it.
struct Arena {
    u8* map = nullptr;
    u8* sent = nullptr;
    u64 size = 0;
    bool read = false;  // the program reads what is written there: it is not in the browser at all
};
inline Arena g_arenas[1024];
inline u8* at(const Place& p) { return g_arenas[p.arena].map + p.offset; }

void done(u32 serial);  // the program may go on with what waited for this submission

void behind(u32 ms);     // how much later it had better begin its next picture, unless this changes before

// ---- link.cpp: the browser ----

namespace link {

bool open(const char* name);  // the gateway's socket (web/desktop/gateway.py); false when no browser is there
size_t send(const std::string& message);  // how many bytes that took
void pack_from_now_on();
void loose_from_now_on();  // each message says which it is: they may come to the page in another order
bool receive(std::string& message);  // the next one; false when the browser has gone
bool failed();                       // it is there still, and has given up this connection: its GPU was lost
// The gateway has a socket for as long as somebody looks at the desktop: a connection to it, or -1.
int next_viewer();
void say_lost(int viewer);  // closes that: the windows are drawn again, by which their programs find out

}  // namespace link

// ---- draw.cpp: from the driver's commands to WebGPU's ----

void describe();               // once the browser has said what its GPU can do: puts it into the header
void start();                  // the same, and makes ready to draw
void run(const Command* c);
void told(const std::string&);  // on the thread that listens to the browser
void away();                   // likewise: nobody looks any more. The program goes on, until it wants to know what was drawn
bool unanswered();             // it does

}  // namespace web
