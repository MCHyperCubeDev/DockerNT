#include "live.hpp"

#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <climits>
#include <cstdlib>
#include <cstring>

namespace setup {
namespace {

constexpr u32 kDirectory = 0x10, kLink = 0x400;  // FILE_ATTRIBUTE_*

std::string lower(std::string s) {
    for (char& c : s)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + 32);
    return s;
}

bool ends_with(const std::string& s, const char* end) {
    const size_t n = std::strlen(end);
    return s.size() >= n && lower(s.substr(s.size() - n)) == end;
}

// Whether a shortcut leads into the Windows directory. Those of other programs would lead nowhere: the programs do not come.
bool leads_to_windows(const std::string& path) {
    const int fd = open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) return false;
    std::string text(256 << 10, '\0');
    const ssize_t n = read(fd, text.data(), text.size());
    close(fd);
    text.resize(n > 0 ? static_cast<size_t>(n) : 0);
    text.erase(std::remove(text.begin(), text.end(), '\0'), text.end());  // UTF-16 becomes ASCII
    text = lower(text);
    for (const char* w : {"%windir%", "%systemroot%", ":\\windows\\"})
        if (text.find(w) != std::string::npos) return true;
    return false;
}

struct Reader {
    Live& live;

    std::vector<std::string> names(const std::string& dir) {
        std::vector<std::string> all;
        DIR* d = opendir(dir.c_str());
        if (!d) {
            live.skipped.push_back(dir + ": " + std::strerror(errno));
            return all;
        }
        while (const dirent* e = readdir(d))
            if (std::strcmp(e->d_name, ".") != 0 && std::strcmp(e->d_name, "..") != 0) all.push_back(e->d_name);
        closedir(d);
        return all;
    }

    // Adds a file, or a directory with `depth` levels of what is in it.
    void add(Node& to, const std::string& name, const std::string& path, int depth) {
        struct stat st{};
        if (lstat(path.c_str(), &st) != 0) {
            live.skipped.push_back(path + ": " + std::strerror(errno));
            return;
        }
        if (!S_ISREG(st.st_mode) && !S_ISDIR(st.st_mode)) return;  // links to elsewhere
        Node* n = nullptr;
        for (auto& c : to.children)
            if (same_name(c->name, name)) n = c.get();
        if (!n) {
            to.children.push_back(std::make_unique<Node>());
            n = to.children.back().get();
            n->name = name;
        }
        if (S_ISREG(st.st_mode)) {
            live.from[n] = path;
            return;
        }
        n->attributes = kDirectory;
        if (!depth) return;
        for (const std::string& below : names(path)) {
            const std::string p = path + "/" + below;
            if (ends_with(path, "/wbem") && lower(below) == "repository") continue;  // in use; made again from the classes
            if (lower(below) == "installer" && lower(path).find("/edge/application/") != std::string::npos) continue;  // all of Edge again, packed
            if (ends_with(path, "/programs") && lower(below) == "startup") continue;  // other programs'
            if (ends_with(below, ".lnk") && lower(p).find("/start menu/") != std::string::npos && !leads_to_windows(p)) continue;
            add(*n, below, p, depth - 1);
        }
    }

    // The directories on the way to `part`, and what is there under its last name.
    void part(const std::string& host, const std::string& part, int depth) {
        Node* n = &live.tree;
        std::string path = host;
        for (size_t a = 0; a <= part.size();) {
            const size_t b = std::min(part.find('/', a), part.size());
            const std::string want = part.substr(a, b - a);
            std::string name;
            struct stat st{};
            if (lstat((path + "/" + want).c_str(), &st) == 0) name = want;
            else
                for (const std::string& have : names(path))
                    if (same_name(have, want)) name = have;
            if (name.empty()) return;
            path += "/" + name;
            const bool last = b == part.size();
            if (!last) {  // the way there may be a link: dockernt.sh makes such a folder
                char real[PATH_MAX];
                if (!realpath(path.c_str(), real)) return;
                path = real;
            }
            add(*n, name, path, last ? depth : 0);
            Node* next = nullptr;
            for (auto& c : n->children)
                if (same_name(c->name, name)) next = c.get();
            if (!next || (!last && !next->directory())) return;
            n = next;
            a = b + 1;
        }
    }
};

}  // namespace

void read_live(const std::string& host, const std::vector<std::string>& parts, Live& live) {
    live.tree.attributes = kDirectory;
    Reader r{live};
    r.part(host, "Windows/System32", 1);
    r.part(host, "Windows/SysWOW64", 1);
    for (const std::string& p : parts) r.part(host, p, 100);
    r.part(host, "Windows/WinSxS", 0);
    for (auto& w : live.tree.children) {
        if (!same_name(w->name, "Windows")) continue;
        for (auto& s : w->children) {
            if (!same_name(s->name, "WinSxS")) continue;
            const std::string path = host + "/" + w->name + "/" + s->name;  // a link in it is followed here too
            for (const std::string& name : r.names(path)) {
                const std::string n = lower(name);
                if ((n.rfind("amd64_microsoft.windows.c", 0) == 0 || n.rfind("x86_microsoft.windows.c", 0) == 0) && n.find("controls") != std::string::npos &&
                    n.find("_6595b64144ccf1df_6.0.") != std::string::npos)
                    r.add(*s, name, path + "/" + name, 1);
            }
        }
    }
}

int architecture_of(const std::string& file) {
    const int fd = open(file.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) return -1;
    u8 b[4096]{};
    const ssize_t n = read(fd, b, sizeof b);
    close(fd);
    if (n < 0x40 || b[0] != 'M' || b[1] != 'Z') return -1;
    const u32 at = le32(b + 0x3C);
    if (at + 6 > static_cast<size_t>(n) || std::memcmp(b + at, "PE\0\0", 4) != 0) return -1;
    const int machine = b[at + 4] | b[at + 5] << 8;
    return machine == 0x8664 ? 9 : machine == 0xAA64 ? 12 : -1;
}

std::string copy_file(const std::string& from, const std::string& to) {
    const int in = open(from.c_str(), O_RDONLY | O_CLOEXEC);
    if (in < 0) return std::strerror(errno);
    const int out = open(to.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (out < 0) {
        close(in);
        fail("%s cannot be written: %s.", to.c_str(), std::strerror(errno));
    }
    std::vector<u8> b(1 << 20);
    std::string why;
    for (;;) {
        const ssize_t n = read(in, b.data(), b.size());
        if (n < 0 && errno == EINTR) continue;
        if (n < 0) why = std::strerror(errno);
        if (n <= 0) break;
        for (ssize_t k = 0; k < n;) {
            const ssize_t w = write(out, b.data() + k, static_cast<size_t>(n - k));
            if (w < 0 && errno == EINTR) continue;
            if (w <= 0) fail(errno == ENOSPC ? "There is not enough space." : "%s cannot be written: %s.", to.c_str(), std::strerror(errno));
            k += w;
        }
    }
    struct stat st{};
    if (fstat(in, &st) == 0) {
        const timespec both[2] = {st.st_mtim, st.st_mtim};
        futimens(out, both);
    }
    close(in);
    close(out);
    if (!why.empty()) unlink(to.c_str());
    return why;
}

}  // namespace setup
