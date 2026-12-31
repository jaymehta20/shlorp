// Updates: fetched quietly, and only what our own key has signed.
#include "app.h"
#include <cstdlib>
#include <utility>

/// The tests have their own list and key.
static Bytes updateFrom(const char *name, const char *real) {
#ifdef DEBUG
  if (const char *s = getenv(name)) return s;
#endif
  (void)name;
  return real;
}
/// Called often, looks at most once an hour. Without a connection it tries again the next time.
void App::checkForUpdate(bool asked) {
  askedForUpdate |= asked;
  if (checking || (!asked && checkedAt && steadyMs() - checkedAt < 3600 * 1000)) return;
  checking = true;
  // also while one waits, so a restart never gives you yesterday's
  background([this, than = update ? update->build : SHLORP_BUILD]() -> Do {
    std::optional<Update> u;
    Bytes file, from = updateFrom("SHLORP_UPDATES", SHLORP_UPDATES);
    auto list = download(from, 64 << 10);
    bool online = list.has_value(), failed = !online;
    if (list)
      if ((u = newer(*list, unhex(updateFrom("SHLORP_KEY", SHLORP_KEY)), platform, than))) {
        if (from != SHLORP_UPDATES)
          u->url = from.substr(0, from.rfind('/')) + u->url.substr(u->url.rfind('/'));
        auto b = download(u->url, 64 << 20);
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
        bool news = !update;
        update = u;
        updateFile = file;
        if (open) return refreshFace();  // the list has a row for it
        if (news) tell("Shlorp " + u->version + " is ready", "Click to update");
      } else if (wanted && failed)
        tell("Could not look for updates", "Is this computer online?");
      else if (wanted)
        tell("Shlorp " SHLORP_VERSION, "You have the newest version");
    };
  });
}
