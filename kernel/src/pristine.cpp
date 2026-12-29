#include "pristine.hpp"

#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cerrno>
#include <cstring>
#include <vector>

#include "log.hpp"
#include "oldlinux.hpp"

namespace pn {

static std::string g_pristine;  // empty: nobody wants to go back

void pristine_init(const std::string& root) {
    std::string at = root;
    while (at.size() > 1 && at.back() == '/') at.pop_back();
    at += ".pristine";
    if (access((at + "/manifest").c_str(), F_OK) == 0) g_pristine = at;
}

static bool copy_all(int from, int to) {
    long long in = 0, out = 0;
    std::vector<char> part;
    for (;;) {
        long n = part.empty() ? copy_range(from, &in, to, &out, 1u << 30) : -1;
        if (n < 0) {  // not between these, or not on this Linux
            if (part.empty()) part.resize(1 << 20);
            n = pread(from, part.data(), part.size(), in);
            for (long put = 0; put < n;) {
                const ssize_t w = pwrite(to, part.data() + put, static_cast<size_t>(n - put), out);
                if (w <= 0) return false;
                put += w, out += w;
            }
            if (n > 0) in += n;
        }
        if (n <= 0) break;
    }
    struct stat a, b;
    if (fstat(from, &a) != 0 || fstat(to, &b) != 0) return false;
    if (a.st_size == b.st_size) return true;
    errno = EIO;
    return false;
}

bool keep_pristine(int fd) {
    struct stat sb, kept;
    if (g_pristine.empty() || fstat(fd, &sb) != 0 || !S_ISREG(sb.st_mode) || sb.st_nlink < 2) return true;
    const std::string number = std::to_string(sb.st_ino), file = g_pristine + "/files/" + number, copy = g_pristine + "/copies/" + number;
    auto there = [&] { return lstat(file.c_str(), &kept) == 0 && kept.st_ino == sb.st_ino && kept.st_dev == sb.st_dev; };
    if (!there()) return true;
    // Another process may be about to do the same, and write as soon as it has.
    const int lock = ::open((g_pristine + "/lock").c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0600);
    if (lock < 0) return false;
    bool ok = true;
    while (flock(lock, LOCK_EX) != 0)
        if (errno != EINTR) {
            ok = false;
            break;
        }
    int e = errno;
    if (ok && there()) {
        const std::string fresh = copy + ".new";
        const int from = ::open(file.c_str(), O_RDONLY | O_CLOEXEC);  // fd may only be for writing
        const int to = from < 0 ? -1 : ::open(fresh.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, sb.st_mode & 0777);
        ok = to >= 0 && copy_all(from, to);
        e = errno;
        if (from >= 0) ::close(from);
        if (to >= 0) ::close(to);
        if (ok) {
            ok = ::rename(fresh.c_str(), copy.c_str()) == 0 && ::unlink(file.c_str()) == 0;
            e = errno;
        }
        if (!ok) {
            ::unlink(fresh.c_str());
            logf("[pristine] %s cannot be kept as it is: %s", file.c_str(), strerror(e));
        }
    }
    ::close(lock);
    errno = e;
    return ok;
}

}  // namespace pn
