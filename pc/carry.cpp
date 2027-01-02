// Big things on their way: see "Something big" in ../PROTOCOL.md. The session only says what should
// come. The bytes take connections of their own, each with a thread, so a text never waits behind a
// film. Everything else here is on the main thread.
#include "big.h"
#include "pipe.h"
#include <thread>

constexpr int lanesEach = 4;  // a single one often does not fill a Wi-Fi

/// Somewhere else, and what it returns on the main thread.
void work(std::function<Do()> act) {
  std::thread([act = std::move(act)] { post(act()); }).detach();
}

/// The speed of the last few seconds.
struct Meter {
  std::vector<std::pair<int64_t, uint64_t>> seen;
  int64_t moved = steadyMs();
  double read(uint64_t done) {
    int64_t now = steadyMs();
    if (seen.empty() || seen.back().second != done) moved = now;
    seen.emplace_back(now, done);
    while (seen.size() > 2 && seen[0].first < now - 3000)
      seen.erase(seen.begin());
    auto time = double(now - seen[0].first) / 1000;
    return time < .5 || done < seen[0].second ? 0 : double(done - seen[0].second) / time;
  }
};

/// One connection for the bytes.
struct Lane {
  const Sock s;
  Bytes early;  // came in before it was a lane

  Lane(Sock s, Bytes early = "") : s(s), early(std::move(early)) {
    int on = 1;
    setsockopt(s, IPPROTO_TCP, TCP_NODELAY, (char *)&on, sizeof on);
    patience(15);
  }
  ~Lane() { closeSock(s); }
  static std::shared_ptr<Lane> call(const Bytes &host, uint16_t port, const Bytes &ticket) try {
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_port = htons(port);
    if (inet_pton(AF_INET, host.c_str(), &a.sin_addr) != 1) return nullptr;
    Sock s = socket(AF_INET, SOCK_STREAM, 0);
    if (s == Sock(-1)) return nullptr;
    auto lane = std::make_shared<Lane>(s);
    nonBlocking(s);  // the system itself would try for two minutes
    connect(s, (sockaddr *)&a, sizeof a);
    fd_set out, bad;
    FD_ZERO(&out);
    FD_SET(s, &out);
    bad = out;
    timeval most{4, 0};
    int error = 0;
    socklen_t n = sizeof error;
    if (select(int(s) + 1, nullptr, &out, &bad, &most) < 1 ||
        getsockopt(s, SOL_SOCKET, SO_ERROR, (char *)&error, &n) || error)
      return nullptr;
    blocking(s);
    lane->send(be(17, 4) + '\x14' + ticket);
    return lane;
  } catch (Bad &) {
    return nullptr;
  }
  void patience(int seconds) {
#ifdef _WIN32
    DWORD time = DWORD(seconds) * 1000;
#else
    timeval time{seconds, 0};
#endif
    for (int what : {SO_RCVTIMEO, SO_SNDTIMEO})
      setsockopt(s, SOL_SOCKET, what, (char *)&time, sizeof time);
  }
  /// Ends whatever it is doing, from any thread.
  void stop() { shutdown(s, 2); }

  Bytes receive(size_t count) {
    Bytes all(count, 0);
    size_t done = std::min(count, early.size());
    memcpy(all.data(), early.data(), done);
    early.erase(0, done);
    while (done < count) {
      auto n = recv(s, all.data() + done, int(count - done), 0);
      if (n <= 0) throw Bad("closed");
      done += size_t(n);
    }
    return all;
  }
  void send(const Bytes &b) {
    for (size_t done = 0; done < b.size();) {
      auto n = ::send(s, b.data() + done, int(b.size() - done), 0);
      if (n <= 0) throw Bad("closed");
      done += size_t(n);
    }
  }
  /// Everything that is still missing, until there is nothing more or the line breaks.
  void fill(Sink &sink, const Bytes &key) {
    while (!sink.isFull()) {
      uint64_t piece = num(receive(4));
      if (piece >= sink.tree.pieces()) throw Bad("piece");
      sink.write(piece, aesOpen(key, piece, receive(sink.tree.length(piece) + 16)));
    }
  }
  /// The other side hangs up when it has all of it: hanging up first could lose the end.
  void empty(Source &source, const Bytes &key) {
    while (auto piece = source.take()) {
      send(be(*piece, 4) + aesSeal(key, *piece, source.read(*piece)));
      source.left(*piece);
    }
    patience(60);
    receive(1);
  }
};
using L = std::shared_ptr<Lane>;

/// Something we get.
struct Link::Getting {
  Bytes clip, from, folder;
  Bytes ticket, key;               // of this try. No ticket: nothing that comes now counts
  std::weak_ptr<Session> session;  // where it was asked
  std::shared_ptr<Sink> sink;
  std::vector<L> lanes;
  bool listed = false;  // FILES came
  bool ready = false;   // the lanes can begin
  bool done = false;    // all of it is here, and gets its name
  int tries = 0, starts = 0;
  uint64_t before = 0;
  Meter meter;
  Progress progress;
  void hangUp() {
    ticket.clear();
    for (auto &lane : lanes)
      lane->stop();
    lanes.clear();
  }
};
/// Something another device gets from us.
struct Link::Giving {
  Bytes clip, to, key;
  std::shared_ptr<Source> source;
  std::vector<L> lanes;
  Meter meter;
  Progress progress;
};

/// Of the one that is furthest behind, when several devices get it at once.
std::optional<Progress> Link::progress(const Bytes &clip) const {
  if (auto g = getting.find(clip); g != getting.end()) return g->second->progress;
  std::optional<Progress> least;
  for (auto &[ticket, g] : giving)
    if (g->clip == clip && (!least || g->progress.part() < least->part())) least = g->progress;
  return least;
}

// ---- getting
void Link::get(const Clip &c, const Bytes &folder) {
  auto from = offered.find(c.id);
  if (!c.big || from == offered.end() || getting.count(c.id)) return;
  auto g = std::make_shared<Getting>();
  g->clip = c.id;
  g->from = from->second;
  g->folder = folder;
  g->progress.total = c.big->size;
  getting[c.id] = g;
  ask(g);
  tick();
}
bool Link::isOn(const G &g, const Bytes &ticket) const {
  auto i = getting.find(g->clip);
  return i != getting.end() && i->second == g && g->ticket == ticket && !g->done;
}
/// Goes on until all of it is here, over lost connections and restarts of the Wi-Fi.
void Link::ask(G g) {
  if (!isOn(g, "")) return;
  auto i = sessions.find(g->from);
  if (i == sessions.end() || !i->second->takesBig) {
    if (!circle.find(g->from)) return finish(g, Ended::gone);
    g->progress.waits = true;
    return after(300, [this, g] { ask(g); });
  }
  g->ticket = randomBytes(16);
  g->key = randomBytes(32);
  g->before = g->sink ? g->sink->received() : 0;
  g->listed = g->ready = g->progress.waits = false;
  g->session = i->second;
  auto &s = *i->second;
  s.post(Get, g->clip + g->ticket + g->key + be(g->sink ? g->sink->firstMissing() : 0, 4) +
                  be(s.weCalled ? 0 : circle.port, 2));
}
void Link::again(G g) {
  g->hangUp();
  g->tries = g->sink && g->sink->received() > g->before ? 0 : g->tries + 1;
  static constexpr int naps[] = {200, 1000, 2000, 4000, 8000};
  after(naps[std::min(g->tries, 4)], [this, g] { ask(g); });
}
void Link::files(G g, uint16_t port, Bytes list) {
  if (std::exchange(g->listed, true)) return;  // once is enough
  if (list.empty()) return finish(g, Ended::gone);
  bool isFirst = !std::exchange(hasTidied, true);
  work([=, this, old = g->sink, folder = g->folder, ticket = g->ticket]() -> Do {
    std::shared_ptr<Sink> sink = old && old->list == list ? old : nullptr;
    auto how = Ended::here;
    if (!sink) try {
        makeFolder(folder);
        if (isFirst) Sink::tidy(folder);
        Tree tree = Tree::parse(list);
        if (roomIn(folder) < tree.size) throw NoDisk("room", true);
        sink = std::make_shared<Sink>(std::move(tree), list, folder);
      } catch (NoDisk &e) {
        how = e.full ? Ended::noRoom : Ended::failed;
      } catch (Bad &) {
        how = Ended::failed;
      }
    return [=, this] {
      if (!isOn(g, ticket)) return;
      if (!sink) return finish(g, how);
      bool isOther = old && old != sink;
      g->sink = sink;
      g->progress.total = sink->tree.size;
      // it changed there while it came: the pieces that come now are not the first ones
      if (isOther) return ++g->starts > 2 ? finish(g, Ended::failed) : again(g);
      if (sink->isFull()) return allHere(g);
      g->ready = true;
      g->meter = {};
      for (auto &lane : g->lanes)
        fill(g, lane);
      if (auto s = sessions.find(g->from); s != sessions.end() && s->second->weCalled)
        open(g->from, port, ticket, [=, this](L lane) {
          if (!isOn(g, ticket)) return;
          if (!lane) return again(g);
          g->lanes.push_back(lane);
          fill(g, lane);
        });
    };
  });
}
void Link::fill(G g, L lane) {
  work([=, this, sink = g->sink, key = g->key, ticket = g->ticket]() -> Do {
    std::optional<Ended> how;
    bool full = false;
    try {
      lane->fill(*sink, key);
      full = true;
    } catch (NoDisk &e) {
      how = e.full ? Ended::noRoom : Ended::failed;
    } catch (Bad &) {}
    return [=, this] {
      if (!isOn(g, ticket)) return;
      full ? allHere(g) : how ? finish(g, *how) : again(g);
    };
  });
}
void Link::allHere(G g) {
  g->done = true;  // the other lanes will say the same
  work([=, this, sink = g->sink]() -> Do {
    std::vector<Bytes> paths;
    try {
      paths = sink->finish();
    } catch (Bad &) {
      paths.clear();
    }
    return [=, this] {
      if (auto i = getting.find(g->clip); i == getting.end() || i->second != g) return;
      finish(g, paths.empty() ? Ended::failed : Ended::here, paths);
    };
  });
}
void Link::finish(G g, Ended how, std::vector<Bytes> paths) {
  if (auto s = sessions.find(g->from);
      s != sessions.end() && !g->ticket.empty() && how != Ended::gone)
    s->second->post(End, g->ticket + char(how != Ended::here));
  g->hangUp();
  // Removing half a big folder takes a while. At quit it has to be done before we go.
  if (g->sink && how != Ended::here && !leaving)
    work([sink = std::move(g->sink)]() -> Do { return [] {}; });
  getting.erase(g->clip);
  if (how == Ended::gone) offered.erase(g->clip);
  ended(Bytes(g->clip), how, std::move(paths));
}
void Link::stopCarrying(const Bytes &idRef) {
  Bytes id = idRef;
  if (auto g = getting.find(id); g != getting.end()) finish(G(g->second), Ended::stopped);
  for (auto &[ticket, g] : std::map(giving)) {
    if (g->clip != id) continue;
    if (auto s = sessions.find(g->to); s != sessions.end()) s->second->post(End, ticket + '\1');
    letGo(ticket);
    ended(id, Ended::stopped, {});
  }
}

// ---- the lanes
/// The side that got through with the session makes them: between the two can be a firewall that
/// lets only one of them call.
void Link::open(const Bytes &to, uint16_t port, const Bytes &ticket,
                std::function<void(L)> opened) {
  Bytes host = sessions.at(to)->pipe->host;
  for (int i = 0; i < lanesEach; i++)
    work([=]() -> Do {
      L lane = Lane::call(host, port, ticket);
      return [=] { opened(lane); };
    });
}
bool Link::knows(const Bytes &ticket) const {
  for (auto &[id, g] : getting)
    if (g->ticket == ticket) return !g->done && g->lanes.size() < 16;
  auto g = giving.find(ticket);
  return g != giving.end() && g->second->source && g->second->lanes.size() < 16;
}
/// Somebody called with a ticket: for what we get, or for what we give.
void Link::came(const Bytes &ticket, std::pair<Sock, Bytes> from) {
  auto lane = std::make_shared<Lane>(from.first, std::move(from.second));
  for (auto &[id, g] : std::map(getting))
    if (g->ticket == ticket) {
      g->lanes.push_back(lane);
      if (g->ready) fill(g, lane);
      return;
    }
  give(ticket, lane);
}

// ---- giving
void Link::asked(const Bytes &id, const Bytes &body) {
  Reader r{body};
  Bytes clip = r.take(16), ticket = r.take(16), key = r.take(32);
  uint64_t from = num(r.take(4));
  auto port = uint16_t(num(r.take(2)));
  for (auto &[old, g] : std::map(giving))
    if (g->clip == clip && g->to == id) letGo(old);
  auto tell = [this, id, ticket](const Bytes &list) {
    auto s = sessions.find(id);
    if (s == sessions.end()) return false;
    s->second->post(Files, ticket + be(s->second->weCalled ? 0 : circle.port, 2) + list);
    return s->second->weCalled;
  };
  auto big = mine.find(clip);
  if (big == mine.end()) return void(tell(""));
  auto g = std::make_shared<Giving>();
  g->clip = clip;
  g->to = id;
  g->key = key;
  g->progress.total = big->second.size;
  g->progress.leaving = true;
  giving[ticket] = g;
  tick();
  work([=, this, paths = big->second.paths]() -> Do {
    Bytes list;
    std::shared_ptr<Source> source;
    try {
      Tree tree(paths);
      list = tree.wire();
      source = std::make_shared<Source>(std::move(tree), from);
    } catch (Bad &) {}
    if (list.size() >= maxClip) list.clear();
    return [=, this] {
      if (auto i = giving.find(ticket); i == giving.end() || i->second != g) return;
      if (list.empty()) {
        letGo(ticket);
        return void(tell(""));
      }
      g->source = source;
      g->progress.total = source->tree.size;
      if (tell(list))
        open(id, port, ticket, [=, this](L lane) {
          if (lane) give(ticket, lane);
        });
    };
  });
}
void Link::give(const Bytes &ticket, L lane) {
  auto i = giving.find(ticket);
  if (i == giving.end() || !i->second->source) return;
  auto &g = *i->second;
  g.lanes.push_back(lane);
  work([lane, source = g.source, key = g.key]() -> Do {
    try {
      lane->empty(*source, key);
    } catch (Bad &) {
      lane->stop();  // the other side asks again for what is missing
    }
    return {};
  });
}
/// No more pieces. The other side hangs up when it hears why: a line that breaks before that looks
/// like bad Wi-Fi, and it would ask again.
void Link::letGo(const Bytes &ticket) {
  auto i = giving.find(ticket);
  if (i == giving.end()) return;
  auto g = i->second;
  giving.erase(i);
  if (g->source) g->source->stop();
  after(3000, [g] {
    for (auto &lane : g->lanes)
      lane->stop();
  });
}

/// FILES and END, by ticket.
void Link::heardAbout(int kind, const Bytes &body) {
  Reader r{body};
  Bytes ticket = r.take(16);
  auto port = kind == Files ? uint16_t(num(r.take(2))) : uint16_t(0);
  Bytes rest = r.rest();
  for (auto &[id, g] : std::map(getting)) {
    if (g->ticket != ticket || g->done) continue;
    if (kind == Files) return files(g, port, rest);
    g->ticket.clear();  // it knows
    return finish(g, rest == "\1" ? Ended::stopped : Ended::gone);
  }
  auto g = giving.find(ticket);
  if (kind != End || g == giving.end()) return;
  Bytes clip = g->second->clip;
  letGo(ticket);
  ended(clip, rest == Bytes(1, 0) ? Ended::sent : Ended::stopped, {});
}

/// How far it is: ten times a second while something is on its way, and never otherwise.
void Link::tick() {
  if (std::exchange(ticking, true)) return;
  after(100, [this] {
    ticking = false;
    for (auto &[id, g] : std::map(getting)) {
      g->progress.done = g->sink ? g->sink->received() : 0;
      g->progress.perSecond = g->meter.read(g->progress.done);
      if (g->ticket.empty() || g->done) continue;
      // nothing came for a while: the line is dead, even if nobody said so. And what was asked in a
      // session that is over gets no answer
      auto s = sessions.find(g->from);
      bool isOver = s == sessions.end() || s->second != g->session.lock();
      if (g->ready ? g->meter.moved < steadyMs() - 8000 : isOver) again(g);
    }
    for (auto &[ticket, g] : std::map(giving)) {
      if (!g->source) continue;
      g->progress.done = g->source->sent();
      g->progress.perSecond = g->meter.read(g->progress.done);
      if (g->meter.moved < steadyMs() - 20'000) letGo(ticket);
    }
    moved();
    if (!getting.empty() || !giving.empty()) tick();
  });
}
/// It is not one of yours any more: nothing goes there, and nothing comes from it.
void Link::forgetBig(const Bytes &device) {
  std::erase_if(offered, [&](auto &o) { return o.second == device; });
  for (auto &[id, g] : std::map(getting))
    if (g->from == device) finish(g, Ended::gone);
  for (auto &[ticket, g] : std::map(giving))
    if (g->to == device) {
      letGo(ticket);
      ended(g->clip, Ended::stopped, {});
    }
}
void Link::stopAll() {
  for (auto &[id, g] : std::map(getting))
    stopCarrying(id);
  for (auto &[ticket, g] : std::map(giving))
    stopCarrying(g->clip);
}
