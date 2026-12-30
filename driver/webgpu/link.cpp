// The way to the browser. The gateway (web/desktop/gateway.py) has taken the browser's WebSocket and passes on its bytes as
// they are, so the framing (RFC 6455) and the packing (RFC 7692) are done here.
#include <sys/socket.h>
#include <sys/uio.h>
#include <sys/un.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstddef>
#include <cstring>
#include <mutex>

#ifdef WEBNT_ZLIB
#include <zlib.h>
#endif

#include "server.hpp"

namespace web::link {

namespace {

int g_socket = -1;
std::string g_name;
bool g_failed = false;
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
void frame(u8 kind, const void* data, size_t n, bool packed = false) {
    u8 head[10] = {u8(0x80 | (packed ? 0x40 : 0) | kind)};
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
        if (k < 0) return;  // whoever listens to the browser finds out too, and says what is to be done
        for (auto& x : v) {
            size_t part = size_t(k) < x.iov_len ? size_t(k) : x.iov_len;
            x.iov_base = static_cast<char*>(x.iov_base) + part, x.iov_len -= part, k -= ssize_t(part);
        }
    }
}

bool g_pack = false;
std::atomic<bool> g_loose = false;
#ifdef WEBNT_ZLIB
// What was sent before is what the next message is packed with: programs ask for nearly the same again and again.
void pack(const std::string& in, std::string& out, bool anew = false) {
    static z_stream& z = *[] {
        auto* s = new z_stream{};
        if (deflateInit2(s, 1, Z_DEFLATED, -15, 8, Z_DEFAULT_STRATEGY) != Z_OK) die("no memory to pack in");
        return s;
    }();
    if (anew) deflateReset(&z);
    out.resize(deflateBound(&z, in.size()) + 16);
    z.next_in = reinterpret_cast<Bytef*>(const_cast<char*>(in.data())), z.avail_in = uInt(in.size());
    z.next_out = reinterpret_cast<Bytef*>(out.data()), z.avail_out = uInt(out.size());
    if (deflate(&z, Z_SYNC_FLUSH) != Z_OK || z.avail_in || !z.avail_out) die("a message could not be packed");
    out.resize(out.size() - z.avail_out - 4);  // without the empty block at the end, which both sides know of
}
bool unpack(std::string& message) {  // the browser packs each by itself
    z_stream z{};
    if (inflateInit2(&z, -15) != Z_OK) return false;
    message.append("\0\0\xff\xff", 4);
    std::string out;
    z.next_in = reinterpret_cast<Bytef*>(message.data()), z.avail_in = uInt(message.size());
    int e;
    do {
        if (out.size() > 1u << 30) return inflateEnd(&z), false;
        const size_t had = out.size();
        out.resize(had + std::max<size_t>(1 << 16, had));
        z.next_out = reinterpret_cast<Bytef*>(out.data() + had), z.avail_out = uInt(out.size() - had);
        e = inflate(&z, Z_SYNC_FLUSH);
        out.resize(out.size() - z.avail_out);
    } while (e == Z_OK && !z.avail_out);
    inflateEnd(&z);
    message = std::move(out);
    return e == Z_OK || e == Z_BUF_ERROR || e == Z_STREAM_END;
}
const char kHello[] = "gpu deflate\n";
#else
void pack(const std::string&, std::string&, bool = false) {}
bool unpack(std::string&) { return false; }
const char kHello[] = "gpu\n";
#endif

}  // namespace

void pack_from_now_on() { g_pack = true; }
void loose_from_now_on() { g_loose = true; }

// For a page that gets some of it over UDP (web/desktop/gateway.py, Gpus): u32 ~0, which no message begins with; u32 number, from 0; u32 how
// many bytes it has when it is unpacked, 0 if it is not packed; the message. The page unpacks it itself, as one stream from number 0 on.
static size_t send_loose(const std::string& message) {
    static u32 number = 0;
    static std::string body, packed;
    u32 head[3] = {~0u, number, 0};
    if (g_pack && !message.empty()) pack(message, packed, !number), head[2] = u32(message.size());
    const std::string& rest = head[2] ? packed : message;
    body.assign(reinterpret_cast<const char*>(head), sizeof head);
    body += rest;
    ++number;
    frame(2, body.data(), body.size());
    return body.size();
}

static int reach(const std::string& name) {
    sockaddr_un a{};
    a.sun_family = AF_UNIX;
    if (name.size() >= sizeof a.sun_path) return -1;
    memcpy(a.sun_path + 1, name.data(), name.size());
    const int s = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (s < 0) return -1;
    if (connect(s, reinterpret_cast<sockaddr*>(&a), socklen_t(offsetof(sockaddr_un, sun_path) + 1 + name.size())) == 0) return s;
    close(s);
    return -1;
}

int next_viewer() {
    const int s = g_name.empty() ? -1 : reach(g_name);
    return s >= 0 || g_name.empty() ? s : reach(g_name + "-none");
}

bool failed() { return g_failed; }

void say_lost(int viewer) {
    (void)!::send(viewer, "lost\n", 5, MSG_NOSIGNAL);
    close(viewer);
}

bool open(const char* name) {
    if (g_socket >= 0) close(g_socket);
    g_name = name;
    g_socket = reach(g_name);
    if (g_socket < 0) return false;
    // The kernel only looks whether the socket is there: this is what tells the gateway that somebody wants the GPU.
    constexpr auto kLength = ssize_t(sizeof kHello - 1);
    return ::send(g_socket, kHello, size_t(kLength), MSG_NOSIGNAL) == kLength;
}

size_t send(const std::string& message) {
    if (g_loose) return send_loose(message);
    if (!g_pack) return frame(2, message.data(), message.size()), message.size();
    static std::string packed;  // only the thread that draws comes here
    pack(message, packed);
    frame(2, packed.data(), packed.size(), true);
    return packed.size();
}

bool receive(std::string& message) {
    message.clear();
    bool packed = false;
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
        if (kind == 8) {
            // Browsers say 1001, going away, when the page is closed or loaded again (RFC 6455, 7.4.1). gpu.js gives no reason.
            const int code = n < 2 ? 0 : u8(part[0]) << 8 | u8(part[1]);
            g_failed = code != 1001;
            return false;
        }
        if (kind == 9) frame(10, part.data(), n);
        if (kind > 2) continue;
        if (kind) packed = h[0] & 64;
        if (message.empty()) message = std::move(part);
        else message += part;
        if (h[0] & 128) return !packed || unpack(message);
    }
}

}  // namespace web::link
