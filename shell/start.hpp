#pragma once
#include "ui.hpp"

// The Start menu: a field to search in, the pinned programs, and all of them.
namespace start {
constexpr UINT kPinned = WM_APP + 2;  // to its window: somebody else changed what is pinned
void init();    // on the taskbar's thread
void toggle();
bool shown();
// For the page's Start; programs by programs::number_of().
void tell_page();  // all programs, now or when they are known
void launch(unsigned program);
void pin(unsigned program, bool on);
void power_menu(HWND owner, POINT at);
}
