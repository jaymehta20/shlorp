// Files, threads and waiting: what core.h needs from Linux.
#include "app.h"
#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <cwctype>
#include <fcntl.h>
#include <mutex>
#include <sys/epoll.h>
#include <sys/eventfd.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

// ---- waiting
static const int waiter = epoll_create1(EPOLL_CLOEXEC),
                 bell = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
static std::map<int, Do> readers;
static std::mutex door;
static std::vector<Do> posted;
static bool over = false;

static void add(int file, uint32_t events) {
  epoll_event e{};
  e.events = events;
  e.data.fd = file;
  epoll_ctl(waiter, EPOLL_CTL_ADD, file, &e);
}
void watch(Sock s) {
  add(s, EPOLLIN | EPOLLOUT | EPOLLRDHUP |
             EPOLLET); // the core reads and writes until it would wait
}
void whenReadable(int file, Do act) {
  readers[file] = std::move(act);
  add(file, EPOLLIN);
}
void post(Do act) {
  {
    std::lock_guard lock(door);
    posted.push_back(std::move(act));
  }
  eventfd_write(bell, 1);
}
static void doPosted() {
  eventfd_t n;
  eventfd_read(bell, &n);
  std::vector<Do> now;
  {
    std::lock_guard lock(door);
    now.swap(posted);
  }
  for (auto &act : now)
    act();
}
void quit() { over = true; }
void loop() {
  whenReadable(bell, doPosted);
  while (!over) {
    int64_t next = runTimers();
    epoll_event events[32];
    int n = epoll_wait(waiter, events, 32,
                       next < 0 ? -1 : int(std::min<int64_t>(next, 60'000)));
    for (int i = 0; i < n && !over; i++) {
      int file = events[i].data.fd;
      if (auto r = readers.find(file); r != readers.end())
        r->second();
      else
        ready(file);
    }
  }
}

// ---- text
static std::optional<std::wstring> lower(const Bytes &s) {
  std::wstring w(s.size(), 0);
  size_t n = mbstowcs(w.data(), s.c_str(), w.size());
  if (n == size_t(-1))
    return {};
  w.resize(n);
  for (wchar_t &c : w)
    c = wchar_t(towlower(wint_t(c)));
  return w;
}
bool containsText(const Bytes &text, const Bytes &words) {
  auto t = lower(text), w = lower(words);
  return t && w && t->find(*w) != std::wstring::npos;
}

// ---- files
Bytes folder() {
  static const Bytes f = [] {
    auto env = [](const char *name) {
      const char *v = getenv(name);
      return Bytes(v ? v : "");
    };
#ifdef DEBUG
    if (Bytes t = env("SHLORP_TEST"); !t.empty()) {
      mkdir(t.c_str(), 0700);
      return t;
    }
#endif
    Bytes data = env("XDG_DATA_HOME");
    if (data.empty() || data[0] != '/')
      data = env("HOME") + "/.local/share";
    Bytes f = data + "/shlorp";
    for (size_t at = 1; (at = f.find('/', at)) != Bytes::npos; at++)
      mkdir(f.substr(0, at).c_str(), 0700);
    mkdir(f.c_str(), 0700);
    return f;
  }();
  return f;
}
static bool writeAll(int file, const Bytes &b) {
  for (size_t at = 0; at < b.size();) {
    auto n = write(file, b.data() + at, b.size() - at);
    if (n < 0 && errno == EINTR)
      continue;
    if (n <= 0)
      return false;
    at += size_t(n);
  }
  return true;
}
std::shared_ptr<Blob> keep(Bytes b) {
  auto o = std::make_shared<Blob>();
  size_t size = o->size = b.size();
  if (size > 256 << 10) {
    // not in /tmp, which is often memory. This file never gets a name, so a
    // crash leaves nothing
    int file = open(folder().c_str(), O_TMPFILE | O_RDWR | O_CLOEXEC, 0600);
    void *v = file >= 0 && writeAll(file, b)
                  ? mmap(nullptr, size, PROT_READ, MAP_SHARED, file, 0)
                  : MAP_FAILED;
    if (file >= 0)
      close(file);
    if (v != MAP_FAILED) {
      o->data = static_cast<const char *>(v);
      o->free = [v, size] { munmap(v, size); };
      return o;
    }
  }
  auto *own = new Bytes(std::move(b));
  o->data = own->data();
  o->free = [own] { delete own; };
  return o;
}

// ---- who this computer is
static Bytes devicesFile() { return folder() + "/devices.dat"; }
void save(const Circle &c) {
  Bytes next = devicesFile() + ".new";
  int file = open(next.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
  if (file < 0)
    return;
  bool ok = writeAll(file, c.save()) && !fsync(file);
  close(file);
  if (ok)
    rename(next.c_str(), devicesFile().c_str());
}
Circle load() {
  Bytes b;
  int file = open(devicesFile().c_str(), O_RDONLY | O_CLOEXEC);
  if (file >= 0) {
    char part[4096];
    for (ssize_t n; (n = read(file, part, sizeof part)) > 0;)
      b.append(part, size_t(n));
    close(file);
    if (auto c = Circle::load(b))
      return *c;
    rename(devicesFile().c_str(), (devicesFile() + ".broken").c_str());
  }
  Circle c;
  save(c);
  return c;
}
