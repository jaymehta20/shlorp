// Finding devices with Avahi, the Bonjour of Linux. It works on a thread of its
// own, and tells the main one what it saw.
#include "linux.h"
#include <avahi-client/client.h>
#include <avahi-client/lookup.h>
#include <avahi-client/publish.h>
#include <avahi-common/alternative.h>
#include <avahi-common/error.h>
#include <avahi-common/malloc.h>
#include <avahi-common/thread-watch.h>
#include <cstdlib>
#include <cstring>
#include <tuple>

static const char *service() {
#ifdef DEBUG
  if (const char *s = getenv("SHLORP_SERVICE")) return s;
#endif
  return "_shlorp._tcp";
}
static bool off() {  // for a test that says itself who is where
  return !strcmp(service(), "none");
}

// everything below belongs to Avahi's thread, or to who holds its lock
static AvahiThreadedPoll *thread;
static AvahiClient *client;
static AvahiEntryGroup *shown;
static AvahiServiceBrowser *looking;
static std::function<void(std::map<Bytes, Found>)> tell;
using Place = std::tuple<int, Bytes, Bytes>;  // network card, name, domain
struct Seen {
  AvahiServiceResolver *resolver;
  std::optional<Found> found;
};
static std::map<Place, Seen> seen;
struct {
  Bytes name, id;
  uint16_t port = 0;
} me;

static void report() {
  std::map<Bytes, Found> all;
  for (auto &[place, s] : seen)
    if (s.found) all[s.found->id] = *s.found;
  post([all] { tell(all); });
}

static Bytes txt(AvahiStringList *list, const char *key) {
  char *value = nullptr;
  size_t n = 0;
  auto *entry = avahi_string_list_find(list, key);
  if (!entry || avahi_string_list_get_pair(entry, nullptr, &value, &n) || !value) return "";
  Bytes out(value, n);
  avahi_free(value);
  return out;
}

/// Also comes again later, when the address or the port changes.
static void resolved(AvahiServiceResolver *, AvahiIfIndex card, AvahiProtocol, AvahiResolverEvent e,
                     const char *name, const char *, const char *domain, const char *,
                     const AvahiAddress *address, uint16_t port, AvahiStringList *list,
                     AvahiLookupResultFlags, void *) {
  auto s = seen.find({card, name, domain});
  if (s == seen.end()) return;
  s->second.found.reset();
  Bytes id = txt(list, "id"), k = txt(list, "k");
  if (e == AVAHI_RESOLVER_FOUND && txt(list, "v") == "2" && id.size() == 32 && k.size() == 1 &&
      k[0] - '0' >= mac && k[0] - '0' <= phone && port && address->proto == AVAHI_PROTO_INET) {
    char host[AVAHI_ADDRESS_STR_MAX];
    avahi_address_snprint(host, sizeof host, address);
    s->second.found = Found{unhex(id), tidy(name), Kind(k[0] - '0'), host, port};
  }
  report();
}

static void browsed(AvahiServiceBrowser *, AvahiIfIndex card, AvahiProtocol protocol,
                    AvahiBrowserEvent e, const char *name, const char *type, const char *domain,
                    AvahiLookupResultFlags, void *) {
  if (e != AVAHI_BROWSER_NEW && e != AVAHI_BROWSER_REMOVE) return;
  Place place{card, name, domain};
  if (auto s = seen.find(place); s != seen.end()) {
    avahi_service_resolver_free(s->second.resolver);
    seen.erase(s);
  }
  if (e == AVAHI_BROWSER_REMOVE) return report();
  if (auto *r =
          avahi_service_resolver_new(client, card, protocol, name, type, domain, AVAHI_PROTO_INET,
                                     AvahiLookupFlags(0), resolved, nullptr))
    seen[place] = {r, {}};
}

static void show();
static void grouped(AvahiEntryGroup *, AvahiEntryGroupState state, void *) {
  if (state != AVAHI_ENTRY_GROUP_COLLISION) return;
  char *other = avahi_alternative_service_name(me.name.c_str());
  me.name = other;
  avahi_free(other);
  show();
}
static void show() {
  if (!me.port || !client || avahi_client_get_state(client) != AVAHI_CLIENT_S_RUNNING) return;
  if (!shown) shown = avahi_entry_group_new(client, grouped, nullptr);
  if (!shown) return;
  avahi_entry_group_reset(shown);
  Bytes id = "id=" + me.id;
  int e = avahi_entry_group_add_service(shown, AVAHI_IF_UNSPEC, AVAHI_PROTO_INET,
                                        AvahiPublishFlags(0), me.name.c_str(), service(), nullptr,
                                        nullptr, me.port, "v=2", id.c_str(), "k=2", nullptr);
  if (e == AVAHI_ERR_COLLISION) return grouped(shown, AVAHI_ENTRY_GROUP_COLLISION, nullptr);
  if (!e) avahi_entry_group_commit(shown);
}

static void connectToAvahi();
static void changedState(AvahiClient *c, AvahiClientState state, void *) {
  client = c;
  if (state == AVAHI_CLIENT_S_RUNNING) {  // it refuses both before that
    show();
    if (!looking)
      looking = avahi_service_browser_new(c, AVAHI_IF_UNSPEC, AVAHI_PROTO_INET, service(), nullptr,
                                          AvahiLookupFlags(0), browsed, nullptr);
  } else if (state == AVAHI_CLIENT_FAILURE) {  // Avahi stopped: wait for it to come back
    seen.clear();
    shown = nullptr;
    looking = nullptr;
    client = nullptr;
    avahi_client_free(c);  // and with it everything that was asked
    report();
    connectToAvahi();
  }
}
static void connectToAvahi() {
  int error;
  client = avahi_client_new(avahi_threaded_poll_get(thread), AVAHI_CLIENT_NO_FAIL, changedState,
                            nullptr, &error);
}

void browse(std::function<void(std::map<Bytes, Found>)> to) {
  if (off() || thread) return;  // it goes on looking by itself
  tell = std::move(to);
  thread = avahi_threaded_poll_new();
  connectToAvahi();
  avahi_threaded_poll_start(thread);
}
void announce(const Bytes &name, uint16_t port, const Bytes &id) {
  if (!thread) return;
  avahi_threaded_poll_lock(thread);
  me = {name, hex(id), port};
  show();
  avahi_threaded_poll_unlock(thread);
}
void goodbye() {
  if (!thread) return;
  avahi_threaded_poll_stop(thread);
  if (client) avahi_client_free(client);
  avahi_threaded_poll_free(thread);
}
