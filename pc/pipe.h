// A connection, and the keys of the one who is on the other end. Only for core.cpp and carry.cpp.
#pragma once
#include "core.h"
#include <algorithm>
#include <cstring>
#include <utility>
#ifdef _WIN32
#include <ws2tcpip.h>
inline bool wouldBlock() {
  int e = WSAGetLastError();
  return e == WSAEWOULDBLOCK || e == WSAENOTCONN;
}
inline void nonBlocking(Sock s) {
  u_long on = 1;
  ioctlsocket(s, FIONBIO, &on);
}
inline void blocking(Sock s) {
  u_long off = 0;
  ioctlsocket(s, FIONBIO, &off);
}
inline void closeSock(Sock s) {
  closesocket(s);
}
#else
#include <arpa/inet.h>
#include <cerrno>
#include <fcntl.h>
#include <netinet/tcp.h>
#include <sys/socket.h>
#include <unistd.h>
inline bool wouldBlock() {
  return errno == EAGAIN || errno == EINPROGRESS || errno == ENOTCONN;
}
inline void nonBlocking(Sock s) {
  fcntl(s, F_SETFL, O_NONBLOCK);
  // a program that we start would keep it open, and the other side would never see us leave
  fcntl(s, F_SETFD, FD_CLOEXEC);
#ifdef SO_NOSIGPIPE  // Linux has no such thing: there the app ignores the signal
  int on = 1;
  setsockopt(s, SOL_SOCKET, SO_NOSIGPIPE, &on, sizeof on);
#endif
}
inline void blocking(Sock s) {
  fcntl(s, F_SETFL, fcntl(s, F_GETFL) & ~O_NONBLOCK);
}
inline void closeSock(Sock s) {
  ::close(s);
}
#endif
constexpr size_t maxHandshake = 512, maxFrame = maxClip + 1024;
enum Msg : uint8_t { Hello = 1, ClipMsg, Ack, Confirm, Ping, Pong, Roster, Get, Files, End };

inline Bytes be(uint64_t n, int count) {
  Bytes b(count, 0);
  for (int i = count; i--; n >>= 8)
    b[i] = char(n);
  return b;
}
inline uint64_t num(const Bytes &b) {
  uint64_t n = 0;
  for (uint8_t c : b)
    n = n << 8 | c;
  return n;
}
struct Reader {
  const Bytes &b;
  size_t at = 0;
  bool done() const { return at == b.size(); }
  Bytes take(size_t n) {
    if (b.size() - at < n) throw Bad("too short");
    at += n;
    return b.substr(at - n, n);
  }
  uint8_t byte() { return uint8_t(take(1)[0]); }
  Bytes rest() { return take(b.size() - at); }
};
inline Bytes shortText(const Bytes &s) {
  return char(uint8_t(std::min<size_t>(255, s.size()))) + s.substr(0, 255);
}

// ---- one connection: messages with their length in front
struct Pipe : std::enable_shared_from_this<Pipe> {
  using P = std::shared_ptr<Pipe>;
  Sock s;
  Bytes in, out, host;
  size_t sentTo = 0, limit = maxHandshake;
  int64_t heard = steadyMs(), next = 0,
          began = 0;  // when the coming message, and the one just read, started to come in
  bool closed = false, last = false;
  bool greeted = false;  // it has said HELLO, so it has the keys it says it has
  std::function<void(const Bytes &)> got;
  Do gone;
  inline static std::map<Sock, P> all;

  static P adopt(Sock s, Bytes host) {
    auto p = std::make_shared<Pipe>();
    p->s = s;
    p->host = std::move(host);
    nonBlocking(s);
    int on = 1;
    setsockopt(s, IPPROTO_TCP, TCP_NODELAY, (char *)&on, sizeof on);
    all[s] = p;
    watch(s);
    return p;
  }
  static P call(const Bytes &host, uint16_t port) {
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_port = htons(port);
    if (inet_pton(AF_INET, host.c_str(), &a.sin_addr) != 1) return nullptr;
    Sock s = socket(AF_INET, SOCK_STREAM, 0);
    if (s == Sock(-1)) return nullptr;
    auto p = adopt(s, host);
    connect(s, (sockaddr *)&a, sizeof a);  // how it went shows at the first read
    return p;
  }
  void write(const Bytes &body) {
    if (closed) return;
    out += be(body.size(), 4) + body;
    push();
  }
  /// A last word before hanging up.
  void sayLast(const Bytes &body) {
    last = true;
    got = nullptr;
    write(body);
  }
  void push() {
    while (!closed && sentTo < out.size()) {
      auto n =
          ::send(s, out.data() + sentTo, int(std::min<size_t>(out.size() - sentTo, 1 << 20)), 0);
      if (n > 0)
        sentTo += size_t(n);
      else {
        if (!wouldBlock()) close();
        return;
      }
    }
    out = {};
    sentTo = 0;
    if (last && !closed) {
      shutdown(s, 1);
      auto p = shared_from_this();
      after(1000, [p] { p->close(); });
      last = false;
    }
  }
  void pull() {
    char buf[1 << 16];
    for (int turns = 0; !closed && turns < 64; turns++) {
      auto n = recv(s, buf, sizeof buf, 0);
      if (n < 0) {
        if (!wouldBlock()) close();
        return;
      }
      if (!n) return close();
      heard = steadyMs();
      if (!got) continue;  // we have said our last word
      if (in.empty()) next = wallMs();
      in.append(buf, size_t(n));
      while (!closed && got && in.size() >= 4) {
        size_t size = num(in.substr(0, 4));
        if (!size || size > limit) return close();
        if (in.size() < 4 + size) {
          if (in.capacity() < 4 + size) in.reserve(4 + size + sizeof buf);
          break;
        }
        Bytes body = in.substr(4, size);
        began = next;
        next = wallMs();
        if (in.size() == 4 + size)
          in = {};
        else
          in.erase(0, 4 + size);
        auto act = got;  // it may put something else in its place while it runs
        try {
          act(body);
        } catch (Bad &) {
          close();
        }
      }
    }
    // the others get a turn, and then on with what is still there: Linux does not call again for
    // that
    if (!closed)
      after(0, [w = weak_from_this()] {
        if (auto p = w.lock()) p->pull();
      });
  }
  void close() {
    if (closed) return;
    closed = true;
    auto me = shared_from_this();
    auto f = std::move(gone);
    auto g = std::move(got);
    got = nullptr;
    gone = nullptr;
    all.erase(s);
    closeSock(s);
    if (f) f();
  }
  /// It goes on without us, for the bytes of something big. Also what came in already.
  std::pair<Sock, Bytes> letGo() {
    closed = true;
    got = nullptr;
    gone = nullptr;
    all.erase(s);
    unwatch(s);
    blocking(s);
    return {s, std::move(in)};
  }
  /// quiet: not while something is still coming in, because an answer can be behind a photo.
  void closeAfter(int64_t ms, std::function<bool()> unless, int64_t quiet = 0) {
    after(ms, [w = weak_from_this(), unless, quiet] {
      auto p = w.lock();
      if (!p || p->closed || unless()) return;
      if (steadyMs() - p->heard < quiet) return p->closeAfter(quiet, unless, quiet);
      p->close();
    });
  }
  void hurryUp() {
    closeAfter(5000, [this] { return greeted; });
  }
};
struct Session {
  std::shared_ptr<Pipe> pipe;
  Bytes sendKey, receiveKey, sending;
  uint64_t sent = 0, received = 0;
  bool dozes = false;  // it waits for login codes, and sleeps too deeply unless it hears from us
  bool takesFiles = false, takesSeveral = false;  // older versions hang up when they get a file
  bool takesBig = false;
  bool hasSaid = false;  // it has answered, so it has also said what it takes
  bool weCalled = false;
  bool isUsed = false;  // somebody looks at that phone
  bool talks = false;
  int64_t talksUntil = 0;
  Session(std::shared_ptr<Pipe> p, const Bytes &shared, const Bytes &pairSecret,
          const Bytes &transcript, bool called)
      : pipe(std::move(p)) {
    Bytes in = hkdf(shared + pairSecret, transcript, "shlorp2 caller>called"),
          out = hkdf(shared + pairSecret, transcript, "shlorp2 called>caller");
    sendKey = called ? out : in;
    receiveKey = called ? in : out;
  }
  void post(Msg kind, const Bytes &body = "") {
    pipe->write(aesSeal(sendKey, sent++, char(kind) + body));
  }
  std::pair<Msg, Bytes> open(const Bytes &b) {
    Bytes p = aesOpen(receiveKey, received++, b);
    if (p.empty() || p[0] < Hello || p[0] > End) throw Bad("kind");
    return {Msg(p[0]), p.substr(1)};
  }
};
