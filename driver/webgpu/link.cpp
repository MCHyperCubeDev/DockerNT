// The way to the browser. The gateway (web/desktop/gateway.py) has taken the browser's WebSocket and passes on its bytes as
// they are, so the framing (RFC 6455) is done here.
#include <sys/socket.h>
#include <sys/uio.h>
#include <sys/un.h>
#include <unistd.h>

#include <cerrno>
#include <cstddef>
#include <cstring>
#include <mutex>

#include "server.hpp"

namespace web::link {

namespace {

int g_socket = -1;
std::mutex g_mu;

bool read_all(void* to, size_t n) {
    auto* p = static_cast<char*>(to);
    while (n) {
        ssize_t k = recv(g_socket, p, n, 0);
        if (k < 0 && errno == EINTR) continue;
        if (k <= 0) return false;
        p += k, n -= size_t(k);
    }
    return true;
}
void frame(u8 kind, const void* data, size_t n) {
    u8 head[10] = {u8(0x80 | kind)};
    size_t h = 2;
    if (n < 126) head[1] = u8(n);
    else if (n < 65536) head[1] = 126, head[2] = u8(n >> 8), head[3] = u8(n), h = 4;
    else {
        head[1] = 127, h = 10;
        for (int i = 0; i < 8; ++i) head[2 + i] = u8(u64(n) >> (56 - 8 * i));
    }
    iovec v[2] = {{head, h}, {const_cast<void*>(data), n}};
    msghdr m{};
    m.msg_iov = v;
    m.msg_iovlen = 2;
    std::lock_guard lk(g_mu);
    while (v[0].iov_len + v[1].iov_len) {
        ssize_t k = sendmsg(g_socket, &m, MSG_NOSIGNAL);
        if (k < 0 && errno == EINTR) continue;
        if (k < 0) die("the browser has gone");
        for (auto& x : v) {
            size_t part = size_t(k) < x.iov_len ? size_t(k) : x.iov_len;
            x.iov_base = static_cast<char*>(x.iov_base) + part, x.iov_len -= part, k -= ssize_t(part);
        }
    }
}

}  // namespace

bool open(const char* name) {
    sockaddr_un a{};
    a.sun_family = AF_UNIX;
    size_t n = strlen(name);
    if (n >= sizeof a.sun_path) return false;
    memcpy(a.sun_path + 1, name, n);
    g_socket = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (g_socket < 0 || connect(g_socket, reinterpret_cast<sockaddr*>(&a), socklen_t(offsetof(sockaddr_un, sun_path) + 1 + n)) != 0) return false;
    // The kernel only looks whether the socket is there: this is what tells the gateway that somebody wants the GPU.
    return ::send(g_socket, "gpu\n", 4, MSG_NOSIGNAL) == 4;
}

void send(const std::string& message) { frame(2, message.data(), message.size()); }

bool receive(std::string& message) {
    message.clear();
    for (;;) {
        u8 h[2], mask[4] = {};
        if (!read_all(h, 2)) return false;
        u64 n = h[1] & 127;
        u8 more[8];
        if (n >= 126) {
            int bytes = n == 126 ? 2 : 8;
            if (!read_all(more, size_t(bytes))) return false;
            n = 0;
            for (int i = 0; i < bytes; ++i) n = n << 8 | more[i];
        }
        if ((h[1] & 128) && !read_all(mask, 4)) return false;
        const int kind = h[0] & 15;
        if (n + message.size() > 1ull << 30) return false;
        std::string part(n, '\0');
        if (n && !read_all(part.data(), n)) return false;
        u32 m;
        memcpy(&m, mask, 4);
        size_t i = 0;
        for (; m && i + 4 <= n; i += 4) {
            u32 x;
            memcpy(&x, &part[i], 4);
            x ^= m;
            memcpy(&part[i], &x, 4);
        }
        for (; m && i < n; ++i) part[i] = char(part[i] ^ char(mask[i & 3]));
        if (kind == 8) return false;
        if (kind == 9) frame(10, part.data(), n);
        if (kind > 2) continue;
        if (message.empty()) message = std::move(part);
        else message += part;
        if (h[0] & 128) return true;
    }
}

}  // namespace web::link
