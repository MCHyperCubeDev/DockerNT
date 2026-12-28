// Plays on the desktop, for windows.mjs to hear in the browser: the sound file it is given, or 1000 Hz on the left and
// 3000 Hz on the right for 20 seconds.
#include <windows.h>
#include <mmsystem.h>
#include <math.h>

static struct {
    char riff[4] = {'R', 'I', 'F', 'F'};
    DWORD size = 36 + sizeof samples;
    char wave[8] = {'W', 'A', 'V', 'E', 'f', 'm', 't', ' '};
    DWORD fmt = 16;
    WORD tag = WAVE_FORMAT_PCM, channels = 2;
    DWORD rate = 48000, bytes = 192000;
    WORD align = 4, bits = 16;
    char data[4] = {'d', 'a', 't', 'a'};
    DWORD length = sizeof samples;
    short samples[20 * 48000][2];
} tone;

int WINAPI wWinMain(HINSTANCE, HINSTANCE, wchar_t* file, int) {
    if (*file) return !PlaySoundW(file, nullptr, SND_FILENAME | SND_SYNC | SND_NODEFAULT);
    for (int i = 0; i < 20 * 48000; ++i)
        for (int c = 0; c < 2; ++c) tone.samples[i][c] = static_cast<short>(8000 * sin(i * (c ? 3000 : 1000) * 2 * 3.14159265358979 / 48000));
    return !PlaySoundW(reinterpret_cast<const wchar_t*>(&tone), nullptr, SND_MEMORY | SND_SYNC | SND_NODEFAULT);
}
