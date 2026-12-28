#include "programs.hpp"

#include <objbase.h>

#include <shellapi.h>
#include <commctrl.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <commoncontrols.h>

#include <algorithm>
#include <memory>
#include <utility>

namespace programs {

static constexpr wchar_t kKey[] = L"Software\\PocketNT\\Shell", kPins[] = L"Pinned";

// Windows has no shortcuts for these: they are apps of the Store there, or found by searching.
static const wchar_t *const kMore[] = {L"notepad.exe", L"winver.exe", L"msinfo32.exe",
                                       L"%ProgramFiles(x86)%\\Microsoft\\Edge\\Application\\msedge.exe"};

// These start and then fail: they need XAML windows, or services of Windows that do not run here
// (docs/roadmap.md).
static const wchar_t *const kNotYet[] = {
    L"taskschd.msc", L"wf.msc", L"printmanagement.msc",
    L"psr.exe", L"osk.exe", L"magnify.exe", L"narrator.exe", L"livecaptions.exe", L"voiceaccess.exe",
    L"recoverydrive.exe", L"dfrgui.exe",
};

static std::wstring system_file(const wchar_t *name) {
    wchar_t dir[MAX_PATH];
    if (*name == L'%') return ExpandEnvironmentStringsW(name, dir, MAX_PATH) ? dir : L"";
    GetSystemDirectoryW(dir, MAX_PATH);
    return std::wstring(dir) + L"\\" + name;
}

static bool same(const std::wstring &a, const std::wstring &b) { return lstrcmpiW(a.c_str(), b.c_str()) == 0; }

// Whether what a shortcut opens is there: the root does not have every program of Windows.
static bool leads_somewhere(const std::wstring &path, std::wstring &target, std::wstring &place) {
    IShellLinkW *link = nullptr;
    IPersistFile *file = nullptr;
    bool ok = true;
    if (SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_IShellLinkW, reinterpret_cast<void **>(&link)))) {
        wchar_t raw[MAX_PATH] = L"", full[MAX_PATH] = L"";
        if (SUCCEEDED(link->QueryInterface(IID_IPersistFile, reinterpret_cast<void **>(&file))) &&
            SUCCEEDED(file->Load(path.c_str(), STGM_READ)) &&
            link->GetPath(raw, MAX_PATH, nullptr, SLGP_RAWPATH) == S_OK && raw[0]) {
            ExpandEnvironmentStringsW(raw, full, MAX_PATH);
            ok = GetFileAttributesW(full) != INVALID_FILE_ATTRIBUTES;
            for (const wchar_t *name : kNotYet) ok &= lstrcmpiW(PathFindFileNameW(full), name) != 0;
            target = full;
        } else if (PIDLIST_ABSOLUTE id = nullptr; SUCCEEDED(link->GetIDList(&id)) && id) {
            wchar_t *name = nullptr;
            if (SUCCEEDED(SHGetNameFromIDList(id, SIGDN_DESKTOPABSOLUTEPARSING, &name))) place = name;
            CoTaskMemFree(name);
            CoTaskMemFree(id);
        }
        // Some start a program for another processor, by way of cmd.
        wchar_t args[512] = L"";
        if (SUCCEEDED(link->GetArguments(args, ARRAYSIZE(args))) && StrStrIW(args, L"/machine ")) ok = false;
        if (file) file->Release();
        link->Release();
    }
    return ok;
}

// What the version information of a program calls it.
static std::wstring description(const std::wstring &path) {
    DWORD none, size = GetFileVersionInfoSizeW(path.c_str(), &none);
    std::vector<BYTE> data(size);
    if (!size || !GetFileVersionInfoW(path.c_str(), 0, size, data.data())) return {};
    struct { WORD language, page; } *t;
    UINT n;
    if (!VerQueryValueW(data.data(), L"\\VarFileInfo\\Translation", reinterpret_cast<void **>(&t), &n) || n < sizeof *t) return {};
    wchar_t name[64], *text;
    wsprintfW(name, L"\\StringFileInfo\\%04x%04x\\FileDescription", t->language, t->page);
    return VerQueryValueW(data.data(), name, reinterpret_cast<void **>(&text), &n) && n ? text : L"";
}

// The name a folder's desktop.ini gives one of its files, in the language of Windows.
static std::wstring translated(const std::wstring &dir, const wchar_t *file) {
    wchar_t from[MAX_PATH], name[128];
    if (!GetPrivateProfileStringW(L"LocalizedFileNames", file, L"", from, MAX_PATH, (dir + L"\\desktop.ini").c_str())) return {};
    return SUCCEEDED(SHLoadIndirectString(from, name, 128, nullptr)) ? name : L"";
}

// Without the arrow that marks a shortcut.
static HICON icon_of(const std::wstring &path) {
    SHFILEINFOW info{};
    auto list = reinterpret_cast<HIMAGELIST>(SHGetFileInfoW(path.c_str(), 0, &info, sizeof info, SHGFI_SYSICONINDEX | SHGFI_LARGEICON));
    return list ? ImageList_GetIcon(list, info.iIcon, ILD_NORMAL) : nullptr;
}

static std::wstring stem(const std::wstring &path) {
    std::wstring name = PathFindFileNameW(path.c_str());
    return name.substr(0, name.rfind(L'.'));
}

static void add(std::vector<Program> &all, const std::wstring &path, std::wstring name, const std::wstring &target, const std::wstring &place) {
    if (name.empty()) {
        SHFILEINFOW info{};
        SHGetFileInfoW(path.c_str(), 0, &info, sizeof info, SHGFI_DISPLAYNAME);
        name = info.szDisplayName;
    }
    for (const Program &p : all)
        if (same(p.name, name)) return;
    all.push_back({name, path, icon_of(path), place, stem(path) + L" " + stem(target), target});
}

static void look_in(std::vector<Program> &all, std::vector<std::wstring> &targets, const std::wstring &dir, int depth) {
    WIN32_FIND_DATAW f;
    HANDLE h = FindFirstFileW((dir + L"\\*").c_str(), &f);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        std::wstring name = f.cFileName, path = dir + L"\\" + name, target, place;
        if (f.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            if (name[0] != L'.' && depth < 4 && !same(name, L"Startup")) look_in(all, targets, path, depth + 1);
        } else if (name.size() > 4 && same(name.substr(name.size() - 4), L".lnk") && leads_somewhere(path, target, place)) {
            add(all, path, translated(dir, f.cFileName), target, place);
            targets.push_back(target);
        }
    } while (FindNextFileW(h, &f));
    FindClose(h);
}

std::vector<Program> *find() {
    auto *all = new std::vector<Program>;
    std::vector<std::wstring> targets;
    for (int folder : {CSIDL_COMMON_PROGRAMS, CSIDL_PROGRAMS}) {
        wchar_t dir[MAX_PATH];
        if (SHGetFolderPathW(nullptr, folder, nullptr, 0, dir) == S_OK) look_in(*all, targets, dir, 0);
    }
    for (const wchar_t *name : kMore) {
        std::wstring path = system_file(name);
        bool have = GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES;
        for (const std::wstring &t : targets) have |= same(t, path);
        if (!have) add(*all, path, description(path), path, L"");
    }
    std::sort(all->begin(), all->end(), [](const Program &a, const Program &b) {
        return CompareStringEx(LOCALE_NAME_USER_DEFAULT, NORM_IGNORECASE, a.name.c_str(), -1, b.name.c_str(), -1, nullptr,
                               nullptr, 0) == CSTR_LESS_THAN;
    });
    return all;
}

// What starts it; no file: the Run dialog. Windows leaves opening these to Explorer's desktop, which does not run here. Explorer's
// windows do.
static std::pair<std::wstring, std::wstring> command(const std::wstring &path, const std::wstring &place) {
    static const wchar_t kRun[] = L"::{2559A1F3-21D7-11D4-BDAF-00C04F60B9F0}", kControlPanel[] = L"::{26EE0668-A00A-44D7-9371-BEB064C98683}";
    if (same(place, kRun)) return {};
    if (same(place, kControlPanel)) return {L"explorer.exe", std::wstring(L"shell:") + kControlPanel};
    if (same(stem(path), L"Administrative Tools")) return {L"explorer.exe", L"\"shell:Common Administrative Tools\""};
    return {path, L""};
}

void start(const Program &p) {
    const auto [file, args] = command(p.path, p.place);
    if (file.empty()) ui::run_dialog(nullptr);
    else ui::open(file.c_str(), args.empty() ? nullptr : args.c_str());
}

int start(const wchar_t *path) {
    std::wstring target, place;
    if (PathMatchSpecW(path, L"*.lnk")) leads_somewhere(path, target, place);
    const auto [file, args] = command(path, place);
    if (file.empty()) return 1;  // not in what write() writes
    SHELLEXECUTEINFOW info{};
    info.cbSize = sizeof info;
    info.fMask = SEE_MASK_NOASYNC;
    info.lpFile = file.c_str();
    info.lpParameters = args.empty() ? nullptr : args.c_str();
    info.nShow = SW_SHOWNORMAL;
    return ShellExecuteExW(&info) ? 0 : 1;
}

std::string utf8(const std::wstring &s) {
    std::string out(static_cast<size_t>(WideCharToMultiByte(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0, nullptr, nullptr)), 0);
    WideCharToMultiByte(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), static_cast<int>(out.size()), nullptr, nullptr);
    return out;
}

// The large icon, without the arrow of a shortcut: "48 " and its pixels, or "0 ".
static std::string pixels(const std::wstring &path) {
    static const IID kList = {0x46EB5926, 0x582E, 0x4017, {0x9F, 0xDF, 0xE8, 0x99, 0x8D, 0xAA, 0x09, 0x50}};  // IID_IImageList: no library has it
    SHFILEINFOW info{};
    IImageList *list = nullptr;
    HICON icon = nullptr;
    if (SHGetFileInfoW(path.c_str(), 0, &info, sizeof info, SHGFI_SYSICONINDEX) &&
        SUCCEEDED(SHGetImageList(SHIL_EXTRALARGE, kList, reinterpret_cast<void **>(&list)))) {
        list->GetIcon(info.iIcon, ILD_NORMAL, &icon);
        list->Release();
    }
    std::string out = pixels(icon);
    if (icon) DestroyIcon(icon);
    return out;
}

std::string pixels(HICON icon) {
    ICONINFO parts{};
    std::string out = "0 ";
    if (!icon || !GetIconInfo(icon, &parts)) return out;
    BITMAP b{};
    if (parts.hbmColor && GetObjectW(parts.hbmColor, sizeof b, &b) && b.bmWidth > 0 && b.bmWidth <= 256 && b.bmHeight == b.bmWidth) {
        BITMAPINFO as{};
        as.bmiHeader = {sizeof as.bmiHeader, b.bmWidth, -b.bmHeight, 1, 32, BI_RGB};
        std::vector<DWORD> colour(static_cast<size_t>(b.bmWidth) * b.bmHeight), mask(colour.size());
        HDC dc = GetDC(nullptr);
        GetDIBits(dc, parts.hbmColor, 0, b.bmHeight, colour.data(), &as, DIB_RGB_COLORS);
        GetDIBits(dc, parts.hbmMask, 0, b.bmHeight, mask.data(), &as, DIB_RGB_COLORS);
        ReleaseDC(nullptr, dc);
        // An old icon says in the mask alone what can be seen through.
        if (std::none_of(colour.begin(), colour.end(), [](DWORD c) { return c >> 24; }))
            for (size_t i = 0; i < colour.size(); ++i) colour[i] = mask[i] & 0xFFFFFF ? 0 : colour[i] | 0xFF000000;
        out = std::to_string(b.bmWidth) + " ";
        for (DWORD c : colour)
            for (int byte : {0, 8, 16, 24})
                for (int half : {4, 0}) out += "0123456789abcdef"[c >> (byte + half) & 15];
    }
    DeleteObject(parts.hbmColor);
    DeleteObject(parts.hbmMask);
    return out;
}

static std::string list(const std::vector<Program> &found) {
    std::string all;
    for (const Program &p : found) {
        if (command(p.path, p.place).first.empty()) continue;
        all += utf8(p.path + L"\t" + p.name + L"\t" + p.target) + "\t" + pixels(p.path) + "\n";
    }
    return all;
}

static bool save(const std::wstring &file, const std::string &all) {
    HANDLE h = CreateFileW(file.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD done = 0;
    const BOOL ok = WriteFile(h, all.data(), static_cast<DWORD>(all.size()), &done, nullptr);
    CloseHandle(h);
    return ok && done == all.size();
}

bool write(const std::wstring &file) {
    std::unique_ptr<std::vector<Program>> found(find());
    return save(file, list(*found));
}

// Another file each time, of a few: the page may still be reading the last one.
bool to_page(const wchar_t *what, const std::string &text) {
    static LONG count;
    wchar_t dir[MAX_PATH] = L"";
    GetTempPathW(MAX_PATH, dir);
    const std::wstring file = std::wstring(dir) + L"pnt" + what + std::to_wstring(InterlockedIncrement(&count) & 7) + L".txt";
    return save(file, text) && ui::to_android(what, file.c_str());
}

bool to_page(const std::vector<Program> &found) { return to_page(L"programs", list(found)); }

unsigned number_of(const std::wstring &path) {  // FNV-1a, of a to z for A to Z
    unsigned n = 2166136261u;
    for (wchar_t c : path) {
        if (c >= L'A' && c <= L'Z') c += L'a' - L'A';
        for (int byte : {0, 8}) n = (n ^ (c >> byte & 0xFF)) * 16777619u;
    }
    return n;
}

std::vector<std::wstring> pins() {
    std::vector<std::wstring> out;
    DWORD size = 0;
    if (RegGetValueW(HKEY_CURRENT_USER, kKey, kPins, RRF_RT_REG_MULTI_SZ, nullptr, nullptr, &size) == ERROR_SUCCESS) {
        std::vector<wchar_t> data(size / 2 + 2);
        RegGetValueW(HKEY_CURRENT_USER, kKey, kPins, RRF_RT_REG_MULTI_SZ, nullptr, data.data(), &size);
        for (const wchar_t *p = data.data(); *p; p += lstrlenW(p) + 1) out.push_back(p);
        return out;
    }
    // Nothing chosen yet.
    wchar_t mine[MAX_PATH] = L"", every[MAX_PATH] = L"";
    SHGetFolderPathW(nullptr, CSIDL_PROGRAMS, nullptr, 0, mine);
    SHGetFolderPathW(nullptr, CSIDL_COMMON_PROGRAMS, nullptr, 0, every);
    out.push_back(std::wstring(mine) + L"\\File Explorer.lnk");
    out.push_back(system_file(L"notepad.exe"));
    out.push_back(std::wstring(mine) + L"\\System Tools\\Command Prompt.lnk");
    out.push_back(std::wstring(every) + L"\\System Tools\\Task Manager.lnk");
    out.push_back(std::wstring(every) + L"\\Administrative Tools\\Registry Editor.lnk");
    out.push_back(std::wstring(every) + L"\\Accessories\\System Tools\\Character Map.lnk");
    return out;
}

void set_pins(const std::vector<std::wstring> &paths) {
    std::wstring all;
    for (const std::wstring &p : paths) all += p + L'\0';
    all += L'\0';
    RegSetKeyValueW(HKEY_CURRENT_USER, kKey, kPins, REG_MULTI_SZ, all.data(), static_cast<DWORD>(all.size() * 2));
}

}
