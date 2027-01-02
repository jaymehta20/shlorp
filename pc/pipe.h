// A connection, and the keys of the one who is on the other end. Only for core.cpp and carry.cpp.
#pragma once
#include "core.h"
#include <algorithm>
#include <cstring>
#include <deque>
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
  int64_t wrote = 0;  // when the socket last took some of it
  bool watched = false;
  bool closed = false, last = false;
  bool greeted = false;  // it has said HELLO, so it has the keys it says it has
  std::function<void(const Bytes &)> got;
  Do gone, opened;  // opened: our call got through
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
    if (!watched && out.size() - sentTo > 256 << 10) {
      watched = true;
      wrote = steadyMs();
      watchSending();
    }
  }
  /// A lot is on its way out and nothing moves either way for 10 seconds: nobody is there.
  void watchSending() {
    after(1000, [w = weak_from_this()] {
      auto p = w.lock();
      if (!p || p->closed) return;
      p->push();  // takes what room there is, long before the system would say that it is ready
      if (p->closed) return;
      if (p->out.empty())
        p->watched = false;
      else if (steadyMs() - std::max(p->wrote, p->heard) > 10'000)
        p->close();
      else
        p->watchSending();
    });
  }
  /// A last word before hanging up.
  void sayLast(const Bytes &body) {
    last = true;
    got = nullptr;
    write(body);
  }
  void push() {
    if (opened) {
      fd_set out;
      FD_ZERO(&out);
      FD_SET(s, &out);
      timeval now{};
      if (select(int(s) + 1, nullptr, &out, nullptr, &now) < 1) return;  // not yet
      int error = 0;
      socklen_t n = sizeof error;
      if (getsockopt(s, SOL_SOCKET, SO_ERROR, (char *)&error, &n) || error) return close();
      std::exchange(opened, nullptr)();
    }
    while (!closed && sentTo < out.size()) {
      // small pieces: Windows takes a whole one, and then nothing until nearly all of it is gone
      auto n =
          ::send(s, out.data() + sentTo, int(std::min<size_t>(out.size() - sentTo, 64 << 10)), 0);
      if (n > 0) {
        sentTo += size_t(n);
        wrote = steadyMs();
      } else {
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
    gone = opened = nullptr;
    all.erase(s);
    closeSock(s);
    if (f) f();
  }
  /// It goes on without us, for the bytes of something big. Also what came in already.
  std::pair<Sock, Bytes> letGo() {
    closed = true;
    got = nullptr;
    gone = opened = nullptr;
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
/// One call to a device with several addresses. The next address joins when those before it had
/// 250 ms. The first that gets through is the call, and the others are closed before a word is
/// said.
struct Race : std::enable_shared_from_this<Race> {
  const std::vector<Bytes> hosts;
  const uint16_t port;
  std::function<void(Pipe::P)> won;
  Do lost;
  Pipe::P winner;
  std::vector<Pipe::P> trying;
  size_t next = 0;
  bool over = false;
  const int64_t until = steadyMs() + 5000;  // for all of it, up to HELLO

  Race(
      std::vector<Bytes> hosts, uint16_t port, std::function<void(Pipe::P)> won, Do lost = [] {})
      : hosts(std::move(hosts)), port(port), won(std::move(won)), lost(std::move(lost)) {}
  void step() {
    if (over) return;
    while (next < hosts.size()) {
      auto p = Pipe::call(hosts[next++], port);
      if (!p) continue;
      auto me = shared_from_this();
      trying.push_back(p);
      p->closeAfter(until - steadyMs(), [q = p.get()] { return q->greeted; });
      p->opened = [me, q = p.get()] { me->win(q->shared_from_this()); };
      p->gone = [me, q = p.get()] {
        std::erase_if(me->trying, [q](auto &t) { return t.get() == q; });
        if (me->trying.empty()) me->step();
      };
      if (next < hosts.size())
        after(250, [me, n = next] {
          if (me->next == n) me->step();
        });
      return;
    }
    if (trying.empty()) close();
  }
  void win(Pipe::P p) {
    over = true;
    winner = p;
    p->gone = nullptr;
    for (auto &q : std::exchange(trying, {}))
      if (q != p) {
        q->gone = nullptr;
        q->close();
      }
    std::exchange(won, nullptr)(p);
  }
  void close() {
    if (winner) return winner->close();
    if (over) return;
    over = true;
    won = nullptr;
    for (auto &q : std::exchange(trying, {})) {
      q->gone = nullptr;
      q->close();
    }
    std::exchange(lost, nullptr)();
  }
};
void work(std::function<Do()>);  // carry.cpp: on another thread, and what it gives back is posted

struct Session : std::enable_shared_from_this<Session> {
  std::shared_ptr<Pipe> pipe;
  Bytes sendKey, receiveKey, sending;
  uint64_t sent = 0, received = 0;
  bool dozes = false;  // it waits for login codes, and sleeps too deeply unless it hears from us
  bool takesFiles = false, takesSeveral = false;  // older versions hang up when they get a file
  bool takesBig = false;
  bool hasSaid = false;  // it has answered, so it has also said what it takes
  bool weCalled = false;
  int call = 0;  // which of our calls it came through
  /// Behind something that is still being sealed. An empty one is not done yet.
  std::deque<std::shared_ptr<Bytes>> later;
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
  /// Sealing something large takes a moment, so another thread does it. The numbers, and with
  /// them the order, are given out here.
  void post(Msg kind, const Bytes &body = "") {
    if (body.size() <= 256 << 10) {
      Bytes sealed = aesSeal(sendKey, sent++, char(kind) + body);
      if (later.empty()) return pipe->write(sealed);
      later.push_back(std::make_shared<Bytes>(std::move(sealed)));
      return;
    }
    auto slot = std::make_shared<Bytes>();
    later.push_back(slot);
    work([me = shared_from_this(), slot, key = sendKey, n = sent++,
          plain = char(kind) + body]() -> Do {
      return [me, slot, sealed = aesSeal(key, n, plain)] {
        *slot = sealed;
        while (!me->later.empty() && !me->later.front()->empty()) {
          me->pipe->write(*me->later.front());
          me->later.pop_front();
        }
      };
    });
  }
  std::pair<Msg, Bytes> open(const Bytes &b) {
    Bytes p = aesOpen(receiveKey, received++, b);
    if (p.empty() || p[0] < Hello || p[0] > End) throw Bad("kind");
    return {Msg(p[0]), p.substr(1)};
  }
};
