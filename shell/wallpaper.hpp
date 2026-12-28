#pragma once
#ifndef UNICODE
#define UNICODE
#define _UNICODE
#endif
#include <windows.h>

namespace wallpaper {
void paint();  // reads the user's setting again; needs COM
bool write(const wchar_t *file);  // the picture as a JPEG, or an empty file where there is none; needs COM
}
