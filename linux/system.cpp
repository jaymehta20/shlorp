// Files, threads and waiting: what core.h needs from Linux.
#include "linux.h"
#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <cwctype>
#include <dirent.h>
#include <fcntl.h>
#include <gio/gio.h>
#include <glib-unix.h>
#include <mutex>
#include <sys/epoll.h>
#include <sys/eventfd.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <thread>
#include <unistd.h>

// ---- waiting
static const int waiter = epoll_create1(EPOLL_CLOEXEC),
                 bell = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
static std::map<int, Do> readers;
// never destroyed: a thread can still hand something over while we exit
static std::mutex &door = *new std::mutex;
static std::vector<Do> &posted = *new std::vector<Do>;
static bool over = false;

static void add(int file, uint32_t events) {
  epoll_event e{};
  e.events = events;
  e.data.fd = file;
  epoll_ctl(waiter, EPOLL_CTL_ADD, file, &e);
}
void watch(Sock s) {
  add(s,
      EPOLLIN | EPOLLOUT | EPOLLRDHUP | EPOLLET);  // the core reads and writes until it would wait
}
void unwatch(Sock s) {
  epoll_ctl(waiter, EPOLL_CTL_DEL, s, nullptr);
}
void whenReadable(int file, Do act) {
  readers[file] = std::move(act);
  add(file, EPOLLIN);
}
void forgetFile(int file) {
  epoll_ctl(waiter, EPOLL_CTL_DEL, file, nullptr);
  readers.erase(file);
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
    if (act) act();
}
void quit() {
  over = true;
  g_main_context_wakeup(nullptr);
}
/// GTK waits for the window, and our own epoll is one more thing it waits for.
void loop(int64_t (*draw)()) {
  whenReadable(bell, doPosted);
  g_unix_fd_add(
      waiter, G_IO_IN,
      [](int, GIOCondition, void *) -> gboolean {
        epoll_event events[32];
        int n = epoll_wait(waiter, events, 32, 0);
        for (int i = 0; i < n && !over; i++) {
          int file = events[i].data.fd;
          if (auto r = readers.find(file); r != readers.end())
            Do(r->second)();
          else
            ready(file);
        }
        return TRUE;
      },
      nullptr);
  while (!over) {
    runTimers();
    int64_t frame = draw(), next = runTimers();  // drawing can add one
    if (frame >= 0) next = next < 0 ? frame : std::min(next, frame);
    guint alarm = next < 0 ? 0
                           : g_timeout_add(
                                 guint(std::min<int64_t>(next, 60'000)),
                                 [](void *) -> gboolean { return TRUE; }, nullptr);
    g_main_context_iteration(nullptr, TRUE);
    if (alarm) g_source_remove(alarm);
  }
}
void background(std::function<Do()> work) {
  std::thread([work = std::move(work)] { post(work()); }).detach();
}

// ---- text
static std::optional<std::wstring> lower(const Bytes &s) {
  std::wstring w(s.size(), 0);
  size_t n = mbstowcs(w.data(), s.c_str(), w.size());
  if (n == size_t(-1)) return {};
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
void makeFolders(const Bytes &path) {
  for (size_t at = 1; (at = path.find('/', at)) != Bytes::npos; at++)
    mkdir(path.substr(0, at).c_str(), 0700);
  mkdir(path.c_str(), 0700);
}
void each(const Bytes &folder, const std::function<void(const Bytes &)> &act) {
  DIR *d = opendir(folder.c_str());
  if (!d) return;
  while (dirent *e = readdir(d))
    if (Bytes n = e->d_name; n != "." && n != "..") act(n);
  closedir(d);
}
void wipe(const Bytes &folder) {
  each(folder, [&](const Bytes &name) { unlink((folder + "/" + name).c_str()); });
  rmdir(folder.c_str());
}
Bytes placeFor(const char *variable, const char *otherwise, const char *name) {
#ifdef DEBUG
  if (const char *t = getenv("SHLORP_TEST")) return Bytes(t) + "/" + otherwise + "/" + name;
#endif
  const char *set = getenv(variable);
  return (set && *set == '/' ? Bytes(set) : Bytes(g_get_home_dir()) + "/" + otherwise) + "/" + name;
}
Bytes folder() {
  static const Bytes f = [] {
#ifdef DEBUG
    Bytes f =
        getenv("SHLORP_TEST") ? getenv("SHLORP_TEST") : placeFor("XDG_DATA_HOME", ".local/share");
#else
    Bytes f = placeFor("XDG_DATA_HOME", ".local/share");
#endif
    makeFolders(f);
    return f;
  }();
  return f;
}
Bytes itself() {
  char path[4096];
  ssize_t n = readlink("/proc/self/exe", path, sizeof path);
  return Bytes(path, size_t(std::max<ssize_t>(0, n)));
}
bool writeAll(int file, const Bytes &b) {
  for (size_t at = 0; at < b.size();) {
    auto n = write(file, b.data() + at, b.size() - at);
    if (n < 0 && errno == EINTR) continue;
    if (n <= 0) return false;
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
    void *v = file >= 0 && writeAll(file, b) ? mmap(nullptr, size, PROT_READ, MAP_SHARED, file, 0)
                                             : MAP_FAILED;
    if (file >= 0) close(file);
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
static Bytes devicesFile() {
  return folder() + "/devices.dat";
}
bool isNew() {
  return access(devicesFile().c_str(), F_OK);
}
void openLink(const Bytes &to) {
  g_app_info_launch_default_for_uri(to.c_str(), nullptr, nullptr);
}
void showFiles(const std::vector<Bytes> &paths) {
  GVariantBuilder all;
  g_variant_builder_init(&all, G_VARIANT_TYPE("as"));
  for (auto &path : paths)
    if (char *uri = g_filename_to_uri(path.c_str(), nullptr, nullptr)) {
      g_variant_builder_add(&all, "s", uri);
      g_free(uri);
    }
  auto *bus = g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, nullptr);
  auto *folder = new Bytes(paths[0].substr(0, paths[0].rfind('/')));
  auto done = [](GObject *bus, GAsyncResult *result, void *data) {
    std::unique_ptr<Bytes> folder((Bytes *)data);
    GVariant *v =
        bus ? g_dbus_connection_call_finish(G_DBUS_CONNECTION(bus), result, nullptr) : nullptr;
    if (v) return g_variant_unref(v);
    // not every file manager can select something
    if (char *uri = g_filename_to_uri(folder->c_str(), nullptr, nullptr)) {
      openLink(uri);
      g_free(uri);
    }
  };
  GVariant *what = g_variant_ref_sink(g_variant_new("(ass)", &all, ""));
  if (bus) {
    g_dbus_connection_call(bus, "org.freedesktop.FileManager1", "/org/freedesktop/FileManager1",
                           "org.freedesktop.FileManager1", "ShowItems", what, nullptr,
                           G_DBUS_CALL_FLAGS_NONE, 3000, nullptr, done, folder);
    g_object_unref(bus);
  } else
    done(nullptr, nullptr, folder);
  g_variant_unref(what);
}
Bytes downloads() {
#ifdef DEBUG
  if (getenv("SHLORP_TEST")) return folder() + "/Downloads";
#endif
  const char *path = g_get_user_special_dir(G_USER_DIRECTORY_DOWNLOAD);
  return path ? path : Bytes(g_get_home_dir()) + "/Downloads";
}
/// All of it or nothing.
static bool writeFile(const Bytes &path, const Bytes &b) {
  Bytes next = path + ".new";
  int file = open(next.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
  if (file < 0) return false;
  bool ok = writeAll(file, b) && !fsync(file);
  close(file);
  if (ok && !rename(next.c_str(), path.c_str())) return true;
  unlink(next.c_str());
  return false;
}
void save(const Circle &c) {
  writeFile(devicesFile(), c.save());
}
std::optional<Bytes> readFile(const Bytes &path, size_t most) {
  int file = open(path.c_str(), O_RDONLY | O_CLOEXEC);
  if (file < 0) return {};
  Bytes b;
  char part[64 << 10];
  ssize_t n = 0;
  while (b.size() <= most && (n = read(file, part, sizeof part)) > 0)
    b.append(part, size_t(n));
  close(file);
  if (n < 0 || b.size() > most) return {};
  return b;
}

// ---- the history
static Bytes historyFile(const Bytes &name) {
  return folder() + "/history/" + name;
}
std::vector<Bytes> kept() {
  std::vector<Bytes> all;
  each(historyFile(""), [&](const Bytes &name) { all.push_back(name); });
  return all;
}
std::optional<Bytes> readKept(const Bytes &name) {
  return readFile(historyFile(name), maxClip + 1024);
}
bool writeKept(const Bytes &name, const Bytes &b) {
  mkdir(historyFile("").c_str(), 0700);
  return writeFile(historyFile(name), b);
}
void removeKept(const Bytes &name) {
  unlink(historyFile(name).c_str());
}

Circle load() {
  if (auto b = readFile(devicesFile())) {
    if (auto c = Circle::load(*b)) return *c;
    rename(devicesFile().c_str(), (devicesFile() + ".broken").c_str());
  }
  Circle c;
  save(c);
  return c;
}
