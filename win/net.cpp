// Finding devices with the Bonjour that is built into Windows, and downloads for updates.
#include "win.h"
#include <ws2tcpip.h>
#include <windns.h>
#include <winhttp.h>
#include <algorithm>
static Wide service() {
#ifdef DEBUG
  wchar_t s[64];
  if (GetEnvironmentVariableW(L"SHLORP_SERVICE", s, 64)) return Wide(s) + L".local";
#endif
  return L"_shlorp._tcp.local";
}
static bool off() {  // Wine has no Bonjour
#ifdef DEBUG
  wchar_t s[8];
  return GetEnvironmentVariableW(L"SHLORP_SERVICE", s, 8) == 4 && !lstrcmpW(s, L"none");
#else
  return false;
#endif
}
static std::function<void(std::map<Bytes, Found>)> tell;
static std::map<Wide, Found> seen;  // by the name on the network
static DNS_SERVICE_CANCEL looking;
static bool isLooking;
static uintptr_t round_ = 0;
static void report() {
  std::map<Bytes, Found> all;
  for (auto &[n, f] : seen)
    add(all, f);
  if (tell) tell(std::move(all));
}

/// By number, because Windows may answer one question twice, on any thread.
struct Asked {
  Wide name;
  uintptr_t round;
  bool twice;
};
static std::map<uintptr_t, Asked> asked;
static void resolve(const Wide &name, uintptr_t round, bool twice);
/// A lookup that fails is tried once more.
static void missed(uintptr_t ticket) {
  auto a = asked.extract(ticket);
  if (!a || a.mapped().twice) return;
  after(1000, [was = a.mapped()] {
    if (was.round == round_) resolve(was.name, was.round, true);
  });
}
/// Adds every other address that the computer has: it may be on two networks. This can take a
/// while, so not on the main thread, and only after the first one is told.
static std::vector<Bytes> addresses(const wchar_t *name, std::vector<Bytes> all) {
  auto one = [&](const void *a) {
    char s[INET_ADDRSTRLEN];
    if (inet_ntop(AF_INET, a, s, sizeof s) && all.size() < 8 &&
        std::find(all.begin(), all.end(), Bytes(s)) == all.end())
      all.push_back(s);
  };
  ADDRINFOW want{}, *list = nullptr;
  want.ai_family = AF_INET;
  want.ai_socktype = SOCK_STREAM;
  if (name && !GetAddrInfoW(name, nullptr, &want, &list)) {
    for (auto *a = list; a; a = a->ai_next)
      one(&((sockaddr_in *)a->ai_addr)->sin_addr);
    FreeAddrInfoW(list);
  }
  std::sort(all.begin(), all.end());  // another order is not news
  return all;
}
static void WINAPI resolved(DWORD status, void *ctx, DNS_SERVICE_INSTANCE *i) {
  if (status || !i) return post([ticket = uintptr_t(ctx)] { missed(ticket); });
  Found f{};
  bool v2 = false;
  for (DWORD k = 0; k < i->dwPropertyCount; k++) {
    Bytes key = narrow(i->keys[k]), value = i->values[k] ? narrow(i->values[k]) : "";
    if (key == "v") v2 = value == "2";
    if (key == "id") f.id = unhex(value);
    if (key == "k" && value.size() == 1) f.kind = Kind(value[0] - '0');
  }
  char first[INET_ADDRSTRLEN];
  if (i->ip4Address && inet_ntop(AF_INET, i->ip4Address, first, sizeof first)) f.hosts = {first};
  f.port = i->wPort;
  if (v2 && f.id.size() == 16 && f.kind >= mac && f.kind <= phone && !f.hosts.empty() && f.port) {
    post([f, ticket = uintptr_t(ctx)]() mutable {
      auto a = asked.extract(ticket);
      if (!a || a.mapped().round != round_) return;
      Wide n = a.mapped().name;
      f.name =
          tidy(narrow(n.substr(0, n.size() - std::min(n.size(), service().size() + 1)).c_str()));
      auto &was = seen[n];
      if (was.id == f.id && std::ranges::count(was.hosts, f.hosts[0])) f.hosts = was.hosts;
      was = f;
      report();
    });
    post([id = f.id, port = f.port, all = addresses(i->pszHostName, f.hosts)] {
      for (auto &[n, was] : seen)
        if (was.id == id && was.port == port && was.hosts != all) {
          was.hosts = all;
          report();
        }
    });
  }
  DnsServiceFreeInstance(i);
}
static void resolve(const Wide &name, uintptr_t round, bool twice) {
  static uintptr_t ticket = 0;
  auto &a = asked[++ticket] = {name, round, twice};
  DNS_SERVICE_RESOLVE_REQUEST q{};
  static DNS_SERVICE_CANCEL c;
  q.Version = DNS_QUERY_REQUEST_VERSION1;
  q.QueryName = a.name.data();
  q.pResolveCompletionCallback = resolved;
  q.pQueryContext = (void *)ticket;
  if (DnsServiceResolve(&q, &c) != DNS_REQUEST_PENDING) missed(ticket);
}
static void WINAPI browsed(DWORD status, void *ctx, DNS_RECORD *list) {
  if (status) return;
  std::vector<std::pair<Wide, bool>> names;
  for (auto *r = (DNS_RECORDW *)list; r; r = r->pNext)
    if (r->wType == DNS_TYPE_PTR && r->Data.PTR.pNameHost)
      names.push_back({r->Data.PTR.pNameHost, r->dwTtl > 0});
  DnsRecordListFree(list, DnsFreeRecordList);
  post([names, r = uintptr_t(ctx)] {
    if (r != round_) return;
    for (auto &[name, here] : names) {
      if (!here) {
        if (seen.erase(name)) report();
        continue;
      }
      resolve(name, r, false);
    }
  });
}
void browse(std::function<void(std::map<Bytes, Found>)> to) {
  tell = std::move(to);
  if (off()) return;
  if (isLooking) DnsServiceBrowseCancel(&looking);
  seen.clear();
  round_++;
  static Wide what;
  what = service();
  DNS_SERVICE_BROWSE_REQUEST q{};
  q.Version = DNS_QUERY_REQUEST_VERSION1;
  q.QueryName = what.c_str();
  q.pBrowseCallback = browsed;
  q.pQueryContext = (void *)round_;
  isLooking = DnsServiceBrowse(&q, &looking) == DNS_REQUEST_PENDING;
  if (!isLooking)
    after(5000, [r = round_] {
      if (r == round_) browse(tell);
    });
}

static DNS_SERVICE_REGISTER_REQUEST *shown;
static void WINAPI registered(DWORD, void *, DNS_SERVICE_INSTANCE *i) {
  if (i) DnsServiceFreeInstance(i);
}
void goodbye() {
  if (shown) DnsServiceDeRegister(shown, nullptr);
  shown = nullptr;
}  // Windows still reads it for a while, and this happens once per new identity: never freed
void announce(const Bytes &name, uint16_t port, const Bytes &id) {
  if (off()) return;
  goodbye();
  wchar_t host[256];
  DWORD n = 256;
  GetComputerNameExW(ComputerNamePhysicalDnsHostname, host, &n);
  Wide full = wide(name) + L"." + service(), h = Wide(host) + L".local", hexId = wide(hex(id));
  const wchar_t *keys[] = {L"v", L"id", L"k"}, *values[] = {L"2", hexId.c_str(), L"2"};
  shown = new DNS_SERVICE_REGISTER_REQUEST{};
  shown->Version = DNS_QUERY_REQUEST_VERSION1;
  shown->pRegisterCompletionCallback = registered;
  shown->pServiceInstance = DnsServiceConstructInstance(full.c_str(), h.c_str(), nullptr, nullptr,
                                                        port, 0, 0, 3, keys, values);
  static DNS_SERVICE_CANCEL c;
  if (!shown->pServiceInstance || DnsServiceRegister(shown, &c) != DNS_REQUEST_PENDING)
    shown = nullptr;
}

std::optional<Bytes> download(const Bytes &from, size_t most) {
  Wide url = wide(from);
  struct Close {
    void operator()(void *h) { WinHttpCloseHandle(h); }
  };
  using H = std::unique_ptr<void, Close>;
  wchar_t host[256], path[2048];
  URL_COMPONENTS u{};
  u.dwStructSize = sizeof u;
  u.lpszHostName = host;
  u.dwHostNameLength = 256;
  u.lpszUrlPath = path;
  u.dwUrlPathLength = 2048;
  if (!WinHttpCrackUrl(url.c_str(), 0, 0, &u)) return {};
  H s(WinHttpOpen(L"Shlorp", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, nullptr, nullptr, 0));
  if (!s) return {};
  H c(WinHttpConnect(s.get(), host, u.nPort, 0));
  if (!c) return {};
  H r(WinHttpOpenRequest(c.get(), L"GET", path, nullptr, WINHTTP_NO_REFERER,
                         WINHTTP_DEFAULT_ACCEPT_TYPES,
                         u.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0));
  if (!r) return {};
  DWORD code = 0, size = sizeof code;
  if (!WinHttpSendRequest(r.get(), nullptr, 0, nullptr, 0, 0, 0) ||
      !WinHttpReceiveResponse(r.get(), nullptr) ||
      !WinHttpQueryHeaders(r.get(), WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, nullptr,
                           &code, &size, nullptr) ||
      code != 200)
    return {};
  Bytes all;
  char buf[1 << 14];
  DWORD n;
  while (true) {
    if (!WinHttpReadData(r.get(), buf, sizeof buf, &n)) return {};
    if (!n) return all;
    all.append(buf, n);
    if (all.size() > most) return {};
  }
}
