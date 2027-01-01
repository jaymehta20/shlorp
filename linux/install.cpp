// Updates in place. The package puts Shlorp where only an administrator can write, so a newer one
// goes in the user's own folder, and the one of the package starts that. Without the package none
// of them starts, so removing it is enough.
#include "linux.h"
#include <algorithm>
#include <curl/curl.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <glib.h>
#include <sys/stat.h>
#include <unistd.h>

#if defined(__x86_64__)
const char *const platform = "linux-x86_64";
#elif defined(__aarch64__)
const char *const platform = "linux-aarch64";
#else
#error "give this processor a name for the list of updates"
#endif

static constexpr const char *first = "SHLORP_STARTED";
static bool restarting = false;

static Bytes newerOnes() {
  return folder() + "/app";
}
/// Each has a folder, so that all of them are called shlorp where the system shows what runs.
static Bytes folderFor(int build) {
  return newerOnes() + "/" + std::to_string(build);
}
Bytes startedAs() {
  const char *path = getenv(first);
  return path ? path : itself();
}
void startNewest(char **words) {
  if (!getenv(first)) setenv(first, itself().c_str(), 1);
  GDir *all = g_dir_open(newerOnes().c_str(), 0, nullptr);
  if (!all) return;
  int best = SHLORP_BUILD;
  while (const char *name = g_dir_read_name(all)) {
    int build = atoi(name);
    Bytes program = folderFor(build) + "/shlorp";
    if (build > SHLORP_BUILD) {
      if (!access(program.c_str(), X_OK)) best = std::max(best, build);  // or it was interrupted
    } else if (program != itself()) {
      unlink(program.c_str());
      rmdir(folderFor(build).c_str());
    }
  }
  g_dir_close(all);
  if (best > SHLORP_BUILD) execv((folderFor(best) + "/shlorp").c_str(), words);
}

bool App::swap() {
  if (!update) return false;
  Bytes to = folderFor(update->build) + "/shlorp", next = to + ".new";
  makeFolders(folderFor(update->build));
  int file = ::open(next.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0700);
  bool ok = file >= 0 && writeAll(file, updateFile) && !fsync(file);
  if (file >= 0) close(file);
  ok = ok && !rename(next.c_str(), to.c_str());
  update.reset();
  return ok;
}
void App::install() {
  restarting = swap();
  if (restarting) return quit();
  tell("The update did not work", "Shlorp tries again later");
}
bool wantsRestart() {
  return restarting;
}
void restart() {
  char name[] = "shlorp", updated[] = "--updated";
  char *words[] = {name, updated, nullptr};
  execv(startedAs().c_str(), words);
}

/// curl is only loaded for this: it would cost more memory than everything else we use.
std::optional<Bytes> download(const Bytes &url, size_t most) {
  static void *curl = dlopen("libcurl.so.4", RTLD_NOW | RTLD_LOCAL);
  if (!curl) return {};
#define FROM_CURL(name) \
  static auto *const name = reinterpret_cast<decltype(&::name)>(dlsym(curl, #name))
  FROM_CURL(curl_easy_init);
  FROM_CURL(curl_easy_setopt);
  FROM_CURL(curl_easy_perform);
  FROM_CURL(curl_easy_cleanup);
  if (!curl_easy_init || !curl_easy_setopt || !curl_easy_perform || !curl_easy_cleanup) return {};
  std::unique_ptr<CURL, decltype(curl_easy_cleanup)> c(curl_easy_init(), curl_easy_cleanup);
  if (!c) return {};
  struct Answer {
    Bytes body;
    size_t most;
  } answer{"", most};
  auto take = +[](char *part, size_t, size_t n, void *to) -> size_t {
    auto *a = static_cast<Answer *>(to);
    if (a->body.size() + n > a->most) return 0;
    a->body.append(part, n);
    return n;
  };
  curl_easy_setopt(c.get(), CURLOPT_URL, url.c_str());
  curl_easy_setopt(c.get(), CURLOPT_WRITEFUNCTION, take);
  curl_easy_setopt(c.get(), CURLOPT_WRITEDATA, &answer);
  curl_easy_setopt(c.get(), CURLOPT_FAILONERROR, 1L);
  curl_easy_setopt(c.get(), CURLOPT_NOSIGNAL, 1L);  // we are on a thread
  curl_easy_setopt(c.get(), CURLOPT_CONNECTTIMEOUT, 20L);
  curl_easy_setopt(c.get(), CURLOPT_LOW_SPEED_LIMIT,
                   1L);  // a connection that says nothing any more
  curl_easy_setopt(c.get(), CURLOPT_LOW_SPEED_TIME, 30L);
  if (curl_easy_perform(c.get()) != CURLE_OK) return {};
  return std::move(answer.body);
}
