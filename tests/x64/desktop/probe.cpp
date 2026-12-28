// Only for now: what user32 makes of the values it reads about touch screens.
#include <windows.h>
#include <cstdio>
int main() { std::printf("digitizer %x, most %x, tablet %x\n", GetSystemMetrics(94), GetSystemMetrics(95), GetSystemMetrics(86)); }
