// Updates: fetched quietly, and only what our own key has signed.
#include "win.h"
#include <utility>

/// The tests have their own list and key.
static Bytes updateFrom(const wchar_t *name, const char *real) {
#ifdef DEBUG
  wchar_t s[512];
  if (GetEnvironmentVariableW(name, s, 512)) return narrow(s);
#endif
  (void)name;
  return real;
}
/// Called often, looks at most once an hour. Without a connection it tries again the next time.
void App::checkForUpdate(bool asked) {
  if (update) return;
  askedForUpdate |= asked;
  if (checking || (!asked && checkedAt && steadyMs() - checkedAt < 3600 * 1000)) return;
  checking = true;
  background([this]() -> Do {
    std::optional<Update> u;
    Bytes file, from = updateFrom(L"SHLORP_UPDATES", SHLORP_UPDATES);
    auto list = download(wide(from), 64 << 10);
    bool online = list.has_value(), failed = !online;
    if (list)
      if ((u = newer(*list, unhex(updateFrom(L"SHLORP_KEY", SHLORP_KEY)), "windows",
                     SHLORP_BUILD))) {
        if (from != SHLORP_UPDATES)
          u->url = from.substr(0, from.rfind('/')) + u->url.substr(u->url.rfind('/'));
        auto b = download(wide(u->url), 64 << 20);
        if (b && b->size() == u->size && hex(sha256(*b)) == u->sum)
          file = std::move(*b);
        else
          u.reset(), failed = true;
      }
    return [this, u, file, online, failed] {
      bool wanted = std::exchange(askedForUpdate, false);
      checking = false;
      if (online) checkedAt = steadyMs();
      if (u) {
        update = u;
        updateFile = file;
        if (open) return refreshFace();  // the list has a row for it
        tell("Shlorp " + u->version + " is ready", "Click to update");
      } else if (wanted && failed)
        tell("Could not look for updates", "Is this PC online?");
      else if (wanted)
        tell("Shlorp " SHLORP_VERSION, "You have the newest version");
    };
  });
}
