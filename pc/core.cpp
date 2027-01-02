#include "pipe.h"
#include <algorithm>
#include <chrono>
#include <cstring>
#include <utility>
constexpr size_t maxRoster = 64 << 10;
/// Nobody removes that many devices. One that says so must not make the roster too big to send.
constexpr size_t maxRemoved = 1000;

// ---- small things
Bytes hex(const Bytes &b) {
  Bytes o;
  for (uint8_t c : b) {
    o += "0123456789abcdef"[c >> 4];
    o += "0123456789abcdef"[c & 15];
  }
  return o;
}
Bytes unhex(const Bytes &h) {
  Bytes o;
  if (h.size() % 2) return o;
  auto v = [](char c) {
    return c >= '0' && c <= '9'   ? c - '0'
           : c >= 'a' && c <= 'f' ? c - 'a' + 10
           : c >= 'A' && c <= 'F' ? c - 'A' + 10
                                  : -1;
  };
  for (size_t i = 0; i < h.size(); i += 2) {
    int a = v(h[i]), b = v(h[i + 1]);
    if (a < 0 || b < 0) return "";
    o += char(a << 4 | b);
  }
  return o;
}
/// How many bytes the letter at i takes, or 0 when this is not UTF-8.
static size_t letter(const char *s, size_t n) {
  uint8_t c = s[0];
  size_t k = c < 0x80                ? 1
             : c >= 0xC2 && c < 0xE0 ? 2
             : c >= 0xE0 && c < 0xF0 ? 3
             : c >= 0xF0 && c < 0xF5 ? 4
                                     : 0;
  if (!k || k > n) return 0;
  for (size_t i = 1; i < k; i++)
    if ((uint8_t(s[i]) & 0xC0) != 0x80) return 0;
  uint8_t d = k > 1 ? s[1] : 0;
  if ((c == 0xE0 && d < 0xA0) || (c == 0xED && d > 0x9F) || (c == 0xF0 && d < 0x90) ||
      (c == 0xF4 && d > 0x8F))
    return 0;
  return k;
}
bool isText(const Bytes &b) {
  for (size_t i = 0; i < b.size();) {
    size_t k = letter(b.data() + i, b.size() - i);
    if (!k) return false;
    i += k;
  }
  return true;
}
static Bytes firstLetters(const char *s, size_t n, size_t most) {
  size_t i = 0;
  while (i < n && most--) {
    size_t k = letter(s + i, n - i);
    if (!k) break;
    i += k;
  }
  return Bytes(s, i);
}
/// Breaks a line or turns the writing around: a control character, U+2028, U+2029 or a
/// direction mark. Not the joiner that emoji are made with.
static bool isHidden(const char *s, size_t k) {
  uint8_t a = uint8_t(s[0]), b = k > 1 ? uint8_t(s[1]) : 0, c = k > 2 ? uint8_t(s[2]) : 0;
  if (k == 1) return a < 32 || a == 127;
  if (k == 2) return (a == 0xC2 && b < 0xA0) || (a == 0xD8 && b == 0x9C);
  return k == 3 && a == 0xE2 &&
         ((b == 0x80 && (c == 0x8E || c == 0x8F || (c >= 0xA8 && c <= 0xAE))) ||
          (b == 0x81 && c >= 0xA6 && c <= 0xA9));
}
/// A device name, which goes into notifications and logs.
Bytes tidy(Bytes s) {
  Bytes name;
  for (size_t i = 0, k; i < s.size() && (k = letter(s.data() + i, s.size() - i)); i += k)
    if (!isHidden(s.data() + i, k)) name.append(s, i, k);
  name.erase(0, name.find_first_not_of(' '));
  name.erase(name.find_last_not_of(' ') + 1);
  name = firstLetters(name.data(), std::min<size_t>(name.size(), 120), 40);
  return name.empty() ? "Device" : name;
}
Bytes fileName(const Bytes &s) {
  Bytes name;
  for (size_t i = 0; i < s.size(); i++) {
    uint8_t a = uint8_t(s[i]), b = i + 2 < s.size() ? uint8_t(s[i + 1]) : 0,
            c = b ? uint8_t(s[i + 2]) : 0;
    // letters that change direction can make "gpj.exe" look like "exe.jpg"
    if (a == 0xE2 && ((b == 0x80 && (c == 0x8E || c == 0x8F || (c >= 0xAA && c <= 0xAE))) ||
                      (b == 0x81 && c >= 0xA6 && c <= 0xA9)))
      i += 2;
    else
      name += a < 32 || a == 127 || strchr("/\\:*?\"<>|", a) ? '_' : s[i];
  }
  name.erase(0, name.find_first_not_of(' '));
  name.erase(name.find_last_not_of(". ") + 1);
  if (name.empty()) return "File";
  Bytes kind = name.substr(std::min(name.size(), name.rfind('.')));
  if (kind.size() > 20) kind.clear();
  Bytes stem = name.substr(0, name.size() - kind.size());
  while (stem.size() + kind.size() > 180) {
    while (stem.size() > 1 && (uint8_t(stem.back()) & 0xC0) == 0x80)
      stem.pop_back();
    stem.pop_back();
  }
  // Windows drops these at the end, and it would be another name
  if (kind.empty()) stem.erase(stem.find_last_not_of(". ") + 1);
  return stem.empty() && kind.empty() ? "File" : stem + kind;
}

Bytes numbered(const Bytes &name, const std::function<bool(const Bytes &)> &isFree) {
  size_t dot = std::min(name.size(), name.rfind('.'));
  if (!dot || name.find(' ', dot) != Bytes::npos) dot = name.size();
  Bytes own = name;
  for (int turn = 2; !isFree(own); turn++)
    own = name.substr(0, dot) + " " + std::to_string(turn) + name.substr(dot);
  return own;
}

Bytes hkdf(const Bytes &secret, const Bytes &salt, const Bytes &info, size_t count) {
  auto hmac = [](Bytes key, const Bytes &data) {
    if (key.size() > 64) key = sha256(key);
    key.resize(64, 0);
    Bytes in = key, out = key;
    for (int i = 0; i < 64; i++) {
      in[i] ^= 0x36;
      out[i] ^= 0x5c;
    }
    return sha256(out + sha256(in + data));
  };
  Bytes prk = hmac(salt, secret), t, all;
  for (char i = 1; all.size() < count; i++)
    all += t = hmac(prk, t + info + Bytes(1, i));
  return all.substr(0, count);
}
Bytes pairingCode(const Bytes &shared, const Bytes &transcript) {
  Bytes s = std::to_string(num(hkdf(shared, transcript, "shlorp2 code", 4)) % 1000000);
  return Bytes(6 - s.size(), '0') + s;
}

// ---- time
int64_t steadyMs() {
  using namespace std::chrono;
  return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}
int64_t wallMs() {
  using namespace std::chrono;
  return duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count();
}
static std::multimap<int64_t, Do> timers;
void after(int64_t ms, Do act) {
  timers.emplace(steadyMs() + ms, std::move(act));
}
int64_t runTimers() {
  int64_t now = steadyMs();
  while (!timers.empty() && timers.begin()->first <= now) {
    auto act = std::move(timers.begin()->second);
    timers.erase(timers.begin());
    act();
  }
  return timers.empty() ? -1 : std::max<int64_t>(1, timers.begin()->first - steadyMs());
}

// ---- copies
static bool oneOf(const Bytes &s, size_t at, std::initializer_list<const char *> all) {
  for (auto a : all)
    if (!s.compare(at, strlen(a), a)) return true;
  return false;
}
static Look lookOf(const Bytes &s, uint32_t &rgb) {
  if (s.size() == 7 && s[0] == '#')
    if (Bytes c = unhex(s.substr(1)); c.size() == 3) {
      rgb = uint32_t(num(c));
      return Look::color;
    }
  bool spaces = std::any_of(s.begin(), s.end(), [](char c) { return isspace(uint8_t(c)); });
  if (!spaces) {
    if ((s.starts_with("http://") && s.size() > 7) || (s.starts_with("https://") && s.size() > 8))
      return Look::link;
    size_t slash = s.find('/');  // example.com/page
    if (slash != Bytes::npos && slash > 3) {
      Bytes host = s.substr(0, slash);
      size_t dot = host.rfind('.');
      bool ok = dot != Bytes::npos && dot > 0 && host.size() - dot > 2 && host[0] != '.' &&
                host.find("..") == Bytes::npos;
      for (size_t i = 0; ok && i < host.size(); i++)
        ok = i > dot ? islower(uint8_t(host[i]))
                     : islower(uint8_t(host[i])) || isdigit(uint8_t(host[i])) || host[i] == '-' ||
                           host[i] == '.';
      if (ok) return Look::link;
    }
  }
  if (s.empty()) return Look::text;
  for (size_t i = 0; i < s.size(); i++)
    if (oneOf(s, i, {"=>", "&&", "||", "</", "()"})) return Look::code;
  if (s.back() == '{' || s.back() == ';') return Look::code;
  if (oneOf(s, 0, {"npm ", "git ", "cd ", "sudo ", "const ", "let ", "func ", "def ", "import "}))
    return Look::code;
  return Look::text;
}
Clip::Clip(bool image, Bytes data, Bytes from, Bytes id, int64_t date, Bytes name)
    : id(id.empty() ? randomBytes(16) : id),
      image(image),
      from(std::move(from)),
      date(date ? date : wallMs()) {
  if (image) {
    look = Look::image;
    title = "Photo";
  } else if (!name.empty()) {
    look = Look::file;
    this->name = title = fileName(name);
  } else if (title = hidden(data); !title.empty()) {
    look = Look::secret;
  } else {
    Bytes start = firstLetters(data.data(), data.size(), 400);
    bool gap = false;
    for (char c : start)
      if (isspace(uint8_t(c)))
        gap = !title.empty();
      else {
        if (gap) title += ' ';
        gap = false;
        title += c;
      }
    size_t a = start.find_first_not_of(" \t\r\n"), z = start.find_last_not_of(" \t\r\n");
    look = lookOf(a == Bytes::npos ? "" : start.substr(a, z - a + 1), rgb);
    for (auto p : {"https://", "http://"})
      if (title.starts_with(p)) {
        title.erase(0, strlen(p));
        if (title.starts_with("www.")) title.erase(0, 4);
        break;
      }
  }
  body = keep(std::move(data));
}
bool Clip::same(const Clip &o) const {
  if (big || o.big) return big == o.big;
  // a picture that was a file leaves as one
  bool left = image && !o.image && source && o.name == source->name;
  return (left || (image == o.image && name == o.name)) && parts.empty() == o.parts.empty() &&
         (body == o.body ||
          (body->size == o.body->size && !memcmp(body->data, o.body->data, body->size)));
}
Clip Clip::again() const {
  Clip c = *this;
  if (image && source) {
    c.image = false;
    c.look = Look::file;
    c.name = c.title = source->name;
  }
  c.source.reset();
  c.id = randomBytes(16);
  c.date = wallMs();
  c.isSent = true;
  return c;
}
bool Clip::isOffer(const Clip &of) const {
  if (!big || !big->paths.empty() || from != of.from || of.big) return false;
  auto all = of.files();
  size_t size = 0;
  for (auto &f : all)
    size += f.size;
  return !all.empty() && big->name == all[0].name && big->count == all.size() && big->size == size;
}
Bytes Clip::pack(const std::vector<File> &files) {
  Bytes all;
  for (auto &f : files) {
    all += shortText(fileName(f.name)) + be(f.data.size(), 4);
    all += f.data;
  }
  return all;
}
Clip Clip::several(Bytes packed, Bytes from, Bytes id, int64_t date) {
  Clip c;
  Reader r{packed};
  std::set<Bytes> names;
  bool some = false;
  while (!r.done()) {
    Bytes raw = r.take(r.byte());
    size_t size = num(r.take(4));
    if (raw.empty() || !isText(raw) || packed.size() - r.at < size || c.parts.size() == maxFiles)
      throw Bad("files");
    Bytes name = numbered(fileName(raw), [&](auto &s) { return names.insert(sameName(s)).second; });
    c.parts.push_back({name, r.at, size});
    r.at += size;
    some |= size > 0;
  }
  if (!some || c.parts.size() < 2) throw Bad("files");
  c.id = id.empty() ? randomBytes(16) : std::move(id);
  c.from = std::move(from);
  c.date = date ? date : wallMs();
  c.look = Look::file;
  c.title = std::to_string(c.parts.size()) + " files: ";
  for (size_t i = 0; i < c.parts.size() && i < 20; i++)
    c.title += (i ? ", " : "") + c.parts[i].name;
  c.body = keep(std::move(packed));
  return c;
}
Clip Clip::offer(Big b, Bytes from, Bytes id, int64_t date) {
  Clip c;
  c.id = id.empty() ? randomBytes(16) : std::move(id);
  c.from = std::move(from);
  c.date = date ? date : wallMs();
  c.look = Look::file;
  b.name = fileName(b.name);
  c.title = b.count == 1 ? b.name : std::to_string(b.count) + " files: " + b.name + ", …";
  c.big = std::move(b);
  c.body = std::make_shared<Blob>();
  return c;
}
std::vector<Clip::Part> Clip::files() const {
  std::vector<Part> all = parts;
  if (big) all.push_back({title, 0, size_t(big->size)});
  if (!name.empty()) all.push_back({name, 0, body->size});
  return all;
}
Bytes Clip::bytes() const {
  if (big)
    return "\5" + be(big->size, 8) + be(big->count, 2) + char(big->isFolder | isSent << 1) +
           shortText(big->name);
  return (!parts.empty()  ? Bytes("\4")
          : !name.empty() ? "\3" + shortText(name)
                          : Bytes(1, char(image ? 2 : 1))) +
         text();
}
Clip Clip::read(Bytes b, const Bytes &from, const Bytes &id, int64_t date) {
  if (b.size() < 2 || b[0] < 1 || b[0] > 5) throw Bad("clip");
  int type = b[0];
  b.erase(0, 1);
  if (type == 5) {
    Reader r{b};
    Big big;
    big.size = num(r.take(8));
    big.count = uint16_t(num(r.take(2)));
    int flags = r.byte();
    big.isFolder = flags & 1;
    big.name = r.take(r.byte());
    if (!big.count || big.size > INT64_MAX || !isText(big.name)) throw Bad("offer");
    Clip c = offer(std::move(big), from, id, date);
    c.isSent = flags & 2;
    return c;
  }
  Bytes name;
  if (type == 3) {
    size_t n = uint8_t(b[0]);
    name = b.substr(1, n);
    if (b.size() <= 1 + n || !n || !isText(name)) throw Bad("file");
    b.erase(0, 1 + n);
  }
  if (type == 1 && !isText(b)) throw Bad("not text");
  if (type == 4) return several(std::move(b), from, id, date);
  return Clip(type == 2, std::move(b), from, id, date, std::move(name));
}
Bytes Clip::wire(bool offered) const {
  return id + be(uint64_t(std::clamp<int64_t>(wallMs() - date, 0, UINT32_MAX)), 4) +
         (offered && source ? offer(*source).bytes() : bytes());
}
Clip Clip::parse(const Bytes &w, const Bytes &from, int64_t began) {
  if (w.size() <= 21) throw Bad("clip");
  return read(w.substr(20), from, w.substr(0, 16), began - int64_t(num(w.substr(16, 4))));
}
Bytes Clip::seal(const Bytes &key) const {
  Bytes n = randomBytes(8);
  return n + aesSeal(key, num(n), id + be(uint64_t(date), 8) + shortText(from) + bytes());
}
Clip Clip::unseal(const Bytes &sealed, const Bytes &key) {
  if (sealed.size() < 8) throw Bad("short");
  Bytes b = aesOpen(key, num(sealed.substr(0, 8)), sealed.substr(8));
  Reader r{b};
  Bytes id = r.take(16);
  auto date = int64_t(num(r.take(8)));
  Bytes from = r.take(r.byte());
  return read(r.rest(), from, id, date);
}
/// Copying the same thing again moves it to the top; one that arrives late takes its place in time.
void History::add(const Clip &c) {
  std::erase_if(clips, [&](auto &o) { return o.id == c.id || o.same(c) || o.isOffer(c); });
  clips.insert(std::find_if(clips.begin(), clips.end(), [&](auto &o) { return o.date <= c.date; }),
               c);
  // the newest stays whatever its size, and after it everything that still fits
  size_t bytes = 0, n = 0;
  std::erase_if(clips, [&](auto &o) {
    if (n && (n >= maxCount || bytes + o.body->size > maxBytes)) return true;
    bytes += o.body->size;
    n++;
    return false;
  });
}
void History::remove(const Bytes &id) {
  std::erase_if(clips, [&](auto &c) { return c.id == id; });
}
std::vector<Clip> History::search(const Bytes &words) const {
  size_t a = words.find_first_not_of(' '), z = words.find_last_not_of(' ');
  if (a == Bytes::npos) return clips;
  Bytes q = words.substr(a, z - a + 1);
  std::vector<Clip> out;
  for (auto &c : clips) {
    bool byTitle = c.image || c.look == Look::secret || c.look == Look::file;
    // shortcut: only the start of a very long text is searched, so that each key stays quick
    size_t n = byTitle ? 0 : std::min<size_t>(c.body->size, 100'000);
    while (n && n < c.body->size && (uint8_t(c.body->data[n]) & 0xC0) == 0x80)
      n--;  // not in the middle of a letter
    if (containsText(byTitle ? c.title : Bytes(c.body->data, n), q)) out.push_back(c);
  }
  return out;
}

// ---- who is yours
const Device *Circle::find(const Bytes &id) const {
  for (auto &d : devices)
    if (d.id == id) return &d;
  return nullptr;
}
static Bytes entry(const Device &d) {
  return '\1' + d.id + char(d.kind) + d.key + be(d.port, 2) + shortText(d.host) + shortText(d.name);
}
static Device entry(Reader &r) {
  Device d;
  d.id = r.take(16);
  d.kind = Kind(r.byte());
  d.key = r.take(65);
  d.port = uint16_t(num(r.take(2)));
  d.host = r.take(r.byte());
  d.name = tidy(r.take(r.byte()));
  return d;
}
Bytes Circle::roster() const {
  Bytes o;
  for (auto &d : devices)
    o += entry(d);
  for (auto &id : removed)
    o += '\0' + id;
  return o;
}
/// What another device knows. Unknown ones are added, a known id never changes its key, removed
/// wins for good.
Circle::News Circle::merge(const Bytes &roster) {
  if (roster.size() > maxRoster) throw Bad("roster");
  Reader r{roster};
  News n;
  while (!r.done()) {
    if (!r.byte()) {
      Bytes gone = r.take(16);
      if (gone == id) {
        n.me = true;
        continue;
      }
      if (find(gone) || removed.size() < maxRemoved) removed.insert(gone);
      if (std::erase_if(devices, [&](auto &d) { return d.id == gone; })) n.gone.push_back(gone);
      std::erase_if(n.fresh, [&](auto &d) { return d.id == gone; });
    } else {
      Device d = entry(r);
      if (d.kind < mac || d.kind > phone || d.id == id || removed.count(d.id) || find(d.id) ||
          devices.size() >= 32 || removed.size() >= maxRemoved)
        continue;
      devices.push_back(d);
      n.fresh.push_back(d);
    }
  }
  return n;
}
Bytes Circle::save() const {
  Bytes o = "shlorp1" + id + key.secret + key.pub + be(port, 2), muted;
  for (auto &d : devices)
    if (d.muted) muted += d.id;
  return o + be(muted.size() / 16, 1) + muted + roster();
}
std::optional<Circle> Circle::load(const Bytes &b) {
  try {
    Reader r{b};
    if (r.take(7) != "shlorp1") return {};
    Circle c;
    c.id = r.take(16);
    c.key.secret = r.take(32);
    c.key.pub = r.take(65);
    c.port = uint16_t(num(r.take(2)));
    std::set<Bytes> muted;
    for (int n = r.byte(); n--;)
      muted.insert(r.take(16));
    c.merge(r.rest());
    for (auto &d : c.devices)
      d.muted = muted.count(d.id);
    return c;
  } catch (Bad &) {
    return {};
  }
}

struct Hi {
  Kind kind;
  uint16_t port;
  Bytes key, name;
  Hi(const Bytes &b) {
    Reader r{b};
    kind = Kind(r.byte());
    if (kind < mac || kind > phone) throw Bad("kind");
    port = uint16_t(num(r.take(2)));
    key = r.take(65);
    name = tidy(r.rest());
  }
};

// ---- listening and looking around
static Link *listening;
static Sock listenSock = Sock(-1);
void Link::start() {
  for (uint16_t p :
       {circle.port,
        uint16_t(
            0)}) {  // the same port as last time, so the others find us again without searching
    Sock s = socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_port = htons(p);
#ifndef _WIN32
    int on = 1;
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &on, sizeof on);
#endif
    if (!bind(s, (sockaddr *)&a, sizeof a) && !listen(s, 16)) {
      socklen_t n = sizeof a;
      getsockname(s, (sockaddr *)&a, &n);
      listener = listenSock = s;
      listening = this;
      nonBlocking(s);
      watch(s);
      if (circle.port != ntohs(a.sin_port)) {
        circle.port = ntohs(a.sin_port);
        save(circle);
      }
      break;
    }
    closeSock(s);
  }
  if (listener == Sock(-1)) {
    after(1000, [this] { start(); });
    return;
  }
  announce();
  for (auto &d : std::vector(circle.devices))
    keep(d.id);
}
void ready(Sock s) {
  if (listening && s == listenSock) {
    sockaddr_in a{};
    socklen_t n = sizeof a;
    for (Sock c; (c = ::accept(s, (sockaddr *)&a, &n)) != Sock(-1); n = sizeof a)
      listening->accept(c);
  } else if (auto i = Pipe::all.find(s); i != Pipe::all.end()) {
    auto p = i->second;
    p->push();
    p->pull();
  }
}
void Link::accept(Sock s) {
  // somebody who only holds connections open must not keep our own devices out
  std::erase_if(strangers, [](auto &p) { return p->greeted || p->closed; });
  if (strangers.size() >= 16) {
    strangers.front()->close();
    strangers.erase(strangers.begin());
  }
  sockaddr_in a{};
  socklen_t n = sizeof a;
  char host[64] = "";
  getpeername(s, (sockaddr *)&a, &n);
  inet_ntop(AF_INET, &a.sin_addr, host, sizeof host);
  auto p = Pipe::adopt(s, host);
  strangers.push_back(p);
  std::weak_ptr<Pipe> w = p;
  p->hurryUp();
  p->got = [this, w](const Bytes &hi) {
    auto p = w.lock();
    if (!p) return;
    if (hi[0] == 0x11 && hi.size() == 17)
      answerPair(p, hi.substr(1));
    else if (hi[0] == 0x12 && hi.size() == 82)
      answerSession(p, hi.substr(1, 16), hi.substr(17));
    else if (hi[0] == 0x14 && hi.size() == 17 && knows(hi.substr(1)))
      came(hi.substr(1), p->letGo());
    else {
      if (hi[0] == 0x13 && hi.size() == 17) {
        Bytes id = hi.substr(1);
        auto c = callers.find(id);
        if (c != callers.end() && c->second.race) {
          c->second.hurry = true;
          after(300, [this, id, old = c->second.race] {
            auto c = callers.find(id);
            if (c != callers.end() && c->second.race == old) old->close();
          });
        }  // it is back, and a call from just before that is never answered
        else if (auto old = sessions.find(id); old != sessions.end())
          ping(id, old->second);  // it lost this one, and we did not notice
        else
          wake(id);
      }
      p->close();
    }
  };
}
void add(std::map<Bytes, Found> &all, const Found &f) {
  auto [i, fresh] = all.emplace(f.id, f);
  if (fresh) return;
  auto hosts = std::move(i->second.hosts);
  for (auto &h : f.hosts)
    if (hosts.size() < 8 && std::find(hosts.begin(), hosts.end(), h) == hosts.end())
      hosts.push_back(h);
  i->second = f;
  i->second.hosts = std::move(hosts);
}
void Link::around(std::map<Bytes, Found> all) {
  all.erase(circle.id);
  std::vector<Bytes> news;
  for (auto &[id, f] : all)
    if (auto o = nearby.find(id); o == nearby.end() || o->second != f) news.push_back(id);
  bool same = all == nearby;
  nearby = std::move(all);
  for (auto &id : news) {
    // A call that is still trying the old address would only run into its time limit.
    if (auto i = callers.find(id); i != callers.end() && i->second.race) {
      auto &r = *i->second.race;
      auto at = where(id).first;
      if (r.winner ? std::find(at.begin(), at.end(), r.winner->host) == at.end() : r.hosts != at)
        again(id);
    }
    wake(id);
  }
  if (!same) changed();
}
std::vector<Found> Link::found() const {
  std::vector<Found> out;
  for (auto &[id, f] : nearby)
    if (!circle.find(id)) out.push_back(f);
  std::sort(out.begin(), out.end(), [](auto &a, auto &b) { return a.name < b.name; });
  return out;
}

// ---- pairing
void Link::set(Pairing p) {
  pairing = p;
  changed();
}
Bytes Link::hello() const {
  return char(kind) + be(circle.port, 2) + circle.key.pub +
         firstLetters(name.data(), name.size(), 40);
}
void Link::startPairing() {
  if (pairing == off) set(looking);
}
void Link::stopPairing() {
  askTurn++;
  askingId.clear();
  agree = nullptr;
  unanswered = false;
  pairing = off;
  if (auto p = std::move(pairingPipe)) {
    pairingPipe = nullptr;
    p->close();
  }
  changed();
}
void Link::pair(const Bytes &id) {
  auto f = nearby.find(id);
  if (pairing != looking || f == nearby.end()) return;
  // somebody who asked us, and has no number yet
  if (auto p = std::exchange(pairingPipe, nullptr)) p->close();
  askingId = id;
  askingName = f->second.name;
  unanswered = false;
  set(asking);
  ask(f->second, ++askTurn);
}
void Link::ask(Found f, int turn) {
  if (turn != askTurn) return;
  auto refused = std::make_shared<bool>(false), answered = std::make_shared<bool>(false);
  auto over = [this, f, turn, refused, answered] {
    if (turn != askTurn) return;
    if (*refused)
      return after(1000, [this, f, turn] { ask(f, turn); });  // until it is adding devices too
    askingId.clear();
    unanswered = !*answered;
    if (pairing != off) set(looking);
  };
  auto talk = [this, f, turn, refused, answered, over](P p) {
    if (turn != askTurn) return p->close();
    std::weak_ptr<Pipe> w = p;
    p->gone = [this, w, over] {
      if (pairingPipe && pairingPipe->closed) {
        pairingPipe = nullptr;
        agree = nullptr;
      }
      over();
    };
    auto key = std::make_shared<Key>(newKey());
    Bytes mine = key->pub + randomBytes(16);
    p->write('\x11' + circle.id);
    p->got = [this, w, key, mine, f, refused, answered, turn](const Bytes &commit) {
      auto p = w.lock();
      *answered = true;
      if (commit.size() != 32) {
        *refused = true;
        return p->close();
      }
      p->write(mine);
      p->got = [this, w, key, mine, f, commit, turn](const Bytes &theirs) {
        if (turn != askTurn) throw Bad("late");
        if (theirs.size() != 97 || theirs.substr(0, 16) != f.id ||
            sha256(theirs.substr(16)) != commit)
          throw Bad("commitment");
        compare(w.lock(), f.id, ecdh(*key, theirs.substr(16, 65)),
                sha256(circle.id + commit + mine + theirs), false);
      };
    };
  };
  std::make_shared<Race>(f.hosts, f.port, talk, over)->step();
}
void Link::answerPair(P p, Bytes id) {
  // both people tapped each other: the lower id is the one that asks
  bool crossed = !askingId.empty() && askingId == id && id < circle.id;
  if (pairingPipe || guesses >= 5 || (pairing != looking && !crossed))
    return p->sayLast(Bytes(1, 0));
  askTurn++;
  askingId.clear();
  pairingPipe = p;
  std::weak_ptr<Pipe> w = p;
  p->gone = [this] {
    if (pairingPipe && pairingPipe->closed) {
      pairingPipe = nullptr;
      agree = nullptr;
      if (pairing != off) set(looking);
    }
  };
  auto key = std::make_shared<Key>(newKey());
  Bytes nonce = randomBytes(16), commit = sha256(key->pub + nonce);
  p->write(commit);
  p->got = [this, w, key, nonce, commit, id](const Bytes &theirs) {
    if (theirs.size() != 81) throw Bad("pair");
    auto p = w.lock();
    // whoever hangs up now knows the number, and may try until it fits: five times a minute
    guesses++;
    after(60000, [this] { guesses = std::max(0, guesses - 1); });
    p->write(circle.id + key->pub + nonce);
    compare(p, id, ecdh(*key, theirs.substr(0, 65)),
            sha256(id + commit + theirs + circle.id + key->pub + nonce), true);
  };
}
/// The same for both sides: show the number, and remember each other once both people said yes.
void Link::compare(P p, Bytes id, Bytes shared, Bytes transcript, bool called) {
  auto s = std::make_shared<Session>(p, shared, hkdf(shared, transcript, "shlorp2 pair"),
                                     transcript, called);
  s->post(Hello, hello());
  p->got = [this, s, id, shared, transcript, turn = askTurn](const Bytes &b) {
    auto [k, body] = s->open(b);
    if (k != Hello) throw Bad("hello");
    // a slow stranger must not change the number while you look at another one
    if (turn != askTurn) throw Bad("late");
    Hi hi(body);
    auto p = s->pipe;
    pairingPipe = p;
    p->greeted = true;
    p->limit = maxRoster;
    std::weak_ptr<Pipe> w = p;
    p->closeAfter(120000, [this, w] { return pairingPipe != w.lock(); });
    struct Yes {
      bool mine = false, yours = false;
    };
    auto yes = std::make_shared<Yes>();
    auto both = [this, s, yes] {
      if (yes->mine && yes->yours) s->post(Roster, circle.roster());
    };
    agree = [this, s, yes, both] {
      if (yes->mine) return;
      yes->mine = agreed = true;
      s->post(Confirm);
      set(comparing);
      both();
    };
    code = pairingCode(shared, transcript);
    agreed = false;
    p->got = [this, s, id, hi, yes, both](const Bytes &b) {
      auto [k, body] = s->open(b);
      if (k == Confirm && !yes->yours) {
        yes->yours = true;
        both();
      }
      if (k != Roster || !yes->mine || !yes->yours) return;
      // one of us was removed while it was away: it has just heard so, and has to come back as
      // somebody new. Both of us may have removed the other.
      if (circle.removed.count(id)) {
        if (Circle(circle).merge(body).me) heard(body);
        throw Bad("removed");
      }
      Bytes old = circle.id;
      Device d{id, hi.key, hi.kind, hi.name, s->pipe->host, hi.port, false};
      heard(body);
      if (old != circle.id) throw Bad("removed");
      drop(id);
      circle.devices.push_back(d);
      askTurn++;
      askingId.clear();
      pairingPipe = nullptr;
      agree = nullptr;
      guesses = 0;
      pairing = off;
      s->pipe->got = [](const Bytes &) {};
      auto p = s->pipe;
      after(200, [p] { p->close(); });  // our last word has to get there
      rosterChanged();
      keep(id);
      joined(d);
    };
    set(comparing);
  };
}

// ---- the devices we know
void Link::forget(const Bytes &idRef) {
  Bytes id = idRef;
  circle.removed.insert(id);
  std::erase_if(circle.devices, [&](auto &d) { return d.id == id; });
  S s = sessions.count(id) ? sessions[id] : nullptr;
  rosterChanged();  // it hears so as well, while it is still connected
  after(200, [this, s, id] {
    if (s) s->pipe->close();
    if (!circle.find(id)) drop(id);
  });
}
void Link::mute(const Bytes &id, bool on) {
  for (auto &d : circle.devices)
    if (d.id == id) d.muted = on;
  save(circle);
  changed();
}
void Link::drop(Bytes id) {
  callers.erase(id);
  waiting.erase(id);
  if (auto i = sessions.find(id); i != sessions.end()) {
    S s = i->second;
    sessions.erase(i);
    s->pipe->close();
  }
  std::erase_if(circle.devices, [&](auto &d) { return d.id == id; });
  forgetBig(id);
}
void Link::rosterChanged() {
  save(circle);
  for (auto &[id, s] : std::map(sessions))
    s->post(Roster, circle.roster());
  changed();
}
void Link::heard(const Bytes &roster) {
  Circle now = circle;
  auto n = now.merge(roster);
  circle = now;
  if (n.me) {  // removed by another device: start clean, as somebody new
    for (auto &d : std::vector(circle.devices))
      drop(d.id);
    uint16_t port = circle.port;
    circle = Circle();
    circle.port = port;
    save(circle);
    announce();
    return changed();
  }
  for (auto &id : n.gone)
    drop(id);
  if (n.fresh.empty() && n.gone.empty()) return;
  rosterChanged();
  for (auto &d : n.fresh) {
    keep(d.id);
    joined(d);
  }
}

// ---- sessions
bool Link::weCall(const Device &d) const {
  return (kind == phone) == (d.kind == phone) ? circle.id < d.id : kind == phone;
}
/// The addresses, the one that worked last first. None: nowhere to call.
std::pair<std::vector<Bytes>, uint16_t> Link::where(const Bytes &id) const {
  auto d = circle.find(id);
  if (auto f = nearby.find(id); f != nearby.end()) {
    auto hosts = f->second.hosts;
    if (auto i = d ? std::find(hosts.begin(), hosts.end(), d->host) : hosts.end(); i != hosts.end())
      std::rotate(hosts.begin(), i, i + 1);
    return {hosts, f->second.port};
  }
  if (!d || d->host.empty() || !d->port) return {};
  return {{d->host}, d->port};
}
/// One caller per device that we have to call. It never gives up, only waits longer.
void Link::keep(const Bytes &id) {
  auto d = circle.find(id);
  if (!d || !weCall(*d) || callers.count(id)) return wake(id);
  callers[id];
  call(id);
}
void Link::nap(const Bytes &id, int call) {
  auto i = callers.find(id);
  if (i == callers.end() || i->second.call != call) return;
  // it can be in our place only while that device is around
  if (auto d = circle.find(id); !d || (!weCall(*d) && !nearby.count(id))) {
    callers.erase(i);
    return;
  }
  auto &c = i->second;
  c.busy = false;
  c.race = nullptr;
  if (std::exchange(c.hurry, false)) {
    c.turn++;
    return after(0, [this, id] { this->call(id); });
  }
  // the session that this was to replace is still there, and its end comes back here
  if (auto s = sessions.find(id); s != sessions.end() && s->second->weCalled) {
    c.busy = true;
    c.call = s->second->call;
    return;
  }
  static const int waits[] = {1, 2, 4, 8, 15, 30, 60};
  int wait = waits[std::min(c.tries++, 6)], turn = ++c.turn;
  after(wait * 1000, [this, id, turn] {
    if (auto i = callers.find(id); i != callers.end() && i->second.turn == turn) this->call(id);
  });
}
void Link::call(const Bytes &idRef) {
  Bytes id = idRef;
  auto d = circle.find(id);
  auto i = callers.find(id);
  if (!d || i == callers.end() || i->second.busy) return;
  auto [hosts, port] = where(id);
  int n = i->second.call = ++calls;
  if (hosts.empty()) return nap(id, n);
  auto talk = [this, id, n, key = d->key](P p) {
    auto i = callers.find(id);
    if (i == callers.end() || i->second.call != n) return p->close();
    p->gone = [this, id, n] { nap(id, n); };
    auto mine = std::make_shared<Key>(newKey());
    p->write('\x12' + circle.id + mine->pub);
    std::weak_ptr<Pipe> w = p;
    p->got = [this, w, mine, id, key, n](const Bytes &theirs) {
      if (theirs.size() != 65) throw Bad("refused");
      auto i = callers.find(id);
      if (i == callers.end()) throw Bad("it got through by itself");
      // a healthy session is not replaced
      if (auto old = sessions.find(id);
          old != sessions.end() && i->second.doubt && old->second->pipe->heard >= i->second.doubt)
        throw Bad("not needed");
      Bytes secret = hkdf(ecdh(circle.key, key), circle.id + id, "shlorp2 pair");
      auto s = std::make_shared<Session>(w.lock(), ecdh(*mine, theirs), secret,
                                         sha256(circle.id + mine->pub + id + theirs), false);
      s->weCalled = true;
      s->call = n;
      run(s, id, key, [this, id] {
        if (auto i = callers.find(id); i != callers.end()) {
          i->second.tries = 0;
          i->second.race = nullptr;
          i->second.hurry = false;
        }
      });
    };
  };
  auto r = std::make_shared<Race>(hosts, port, talk, [this, id, n] { nap(id, n); });
  i->second.doubt = 0;
  i->second.busy = true;
  i->second.race = r;
  i->second.turn++;
  r->step();
}
/// Try now instead of later. If it is the other side that calls, ask it to.
void Link::wake(const Bytes &idRef) {
  Bytes id = idRef;
  auto d = circle.find(id);
  if (sessions.count(id) || !d) return;
  if (weCall(*d) || callers.count(id)) return call(id);
  after(3000, [this, id] { callBack(id); });
  askCall(id);
}
void Link::askCall(const Bytes &id) {
  auto [hosts, port] = where(id);
  std::make_shared<Race>(hosts, port, [this](P p) { p->sayLast('\x13' + circle.id); })->step();
}
/// The network, or its address, is another one: a call that is still under way leads nowhere.
void Link::again(const Bytes &id) {
  auto i = callers.find(id);
  if (i == callers.end()) return;
  i->second.tries = 0;
  if (auto r = i->second.race; r && !(r->winner && r->winner->greeted)) {
    i->second.hurry = true;
    r->close();
  }
}
/// Nothing came back: the connection is likely dead. A new one, while the old one still stands.
void Link::redial(const Bytes &id, int64_t asked) {
  auto i = callers.find(id);
  if (i == callers.end()) return askCall(id);
  if (i->second.race) return;  // one is on its way already
  i->second.busy = false;
  call(id);
  if (i = callers.find(id); i != callers.end() && i->second.race) i->second.doubt = asked;
}
/// It should have called by now. A firewall on this computer keeps calls out, but lets ours
/// through.
void Link::callBack(const Bytes &id) {
  auto d = circle.find(id);
  if (!d || weCall(*d) || sessions.count(id) || callers.count(id) || !nearby.count(id)) return;
  callers[id];
  call(id);
}
void Link::answerSession(P p, Bytes id, Bytes theirs) {
  auto d = circle.find(id);
  if (!d) return p->sayLast(Bytes(1, 0));
  Key mine = newKey();
  Bytes shared = ecdh(mine, theirs),
        secret = hkdf(ecdh(circle.key, d->key), id + circle.id, "shlorp2 pair");
  p->write(mine.pub);
  run(std::make_shared<Session>(p, shared, secret, sha256(id + theirs + circle.id + mine.pub),
                                true),
      id, d->key, [this, id] {
        if (auto d = circle.find(id); d && !weCall(*d)) callers.erase(id);
      });
}
void Link::run(S s, Bytes id, Bytes key, Do known) {
  s->post(Hello, hello());
  s->pipe->got = [this, s, id, key, known](const Bytes &b) {
    auto [k, body] = s->open(b);
    if (k != Hello) throw Bad("hello");
    Hi hi(body);
    auto d = std::find_if(circle.devices.begin(), circle.devices.end(),
                          [&](auto &d) { return d.id == id && d.key == key; });
    if (d == circle.devices.end() || hi.key != key) throw Bad("not who it says");
    s->pipe->greeted = true;
    known();
    s->pipe->limit = maxFrame;
    Device now = *d;
    now.name = hi.name;
    now.host = s->pipe->host;
    now.port = hi.port;
    if (now != *d) {
      *d = now;
      save(circle);
    }
    S old = sessions.count(id) ? sessions[id] : nullptr;
    sessions[id] = s;
    if (old) old->pipe->close();
    auto was = std::move(s->pipe->gone);
    std::weak_ptr<Session> w = s;
    s->pipe->gone = [this, was, w, id] {
      if (auto i = sessions.find(id); i != sessions.end() && i->second == w.lock()) {
        sessions.erase(i);
        changed();
      }
      if (was) was();
    };
    s->pipe->got = [this, s, id, from = hi.name, byPhone = hi.kind == phone](const Bytes &b) {
      auto [k, body] = s->open(b);
      if (auto i = sessions.find(id); i == sessions.end() || i->second != s)
        return s->pipe->close();
      // removed a moment ago: it only still hears so, and cannot bring somebody new
      if (!circle.find(id)) return;
      switch (k) {
        case ClipMsg: {
          Clip c = Clip::parse(body, from, s->pipe->began);
          s->post(Ack, c.id);
          // computers send by themselves, people with a phone mean it
          c.byPhone = byPhone;
          c.late = !byPhone && c.date < wallMs() - 300'000;
          if (std::find(seen.begin(), seen.end(), c.id) != seen.end()) break;
          if (seen.size() > 200) seen.erase(seen.begin());
          seen.push_back(c.id);
          if (c.big) offered[c.id] = id;
          arrived(c);
          break;
        }
        case Ack:
          if (s->sending.empty() || body != s->sending) break;
          s->sending.clear();
          std::erase_if(waiting[id], [&](auto &c) { return c.id == body; });
          changed();
          flush(id);
          break;
        case Ping:
          if (!body.empty() && body[0] == 1) s->dozes = true;
          s->post(Pong);
          if (!body.empty() && (body[0] == 3 || body[0] == 4)) s->isUsed = body[0] == 3;
          if (bool *can = body.empty()   ? nullptr
                          : body[0] == 2 ? &s->takesFiles
                          : body[0] == 6 ? &s->takesSeveral
                          : body[0] == 7 ? &s->takesBig
                                         : nullptr;
              can && !*can) {
            *can = true;
            changed();
            flush(id);
          }
          break;
        case Pong:
          if (!std::exchange(s->hasSaid, true)) flush(id);
          break;
        case Get:
          asked(id, body);
          break;
        case Files:
        case End:
          heardAbout(k, body);
          break;
        case Roster:
          heard(body);
          break;
        default:
          break;
      }
    };
    s->post(Roster, circle.roster());
    s->post(Ping, "\2");  // files are welcome
    s->post(Ping, "\6");  // also several at once
    s->post(Ping, "\7");  // and what is too big for that
    changed();
    flush(id);
  };
}
static bool fits(const Clip &c, const Session &s) {
  if (c.big || (c.source && (s.takesBig || !s.hasSaid))) return s.takesBig;
  return c.look != Look::file || (c.parts.empty() ? s.takesFiles : s.takesSeveral);
}
/// Waiting because a device is away, not because it is on its way right now.
bool Link::isWaiting(const Clip &c) const {
  for (auto &[id, all] : waiting) {
    auto s = sessions.find(id);
    for (auto &w : all)
      if (c.same(w) && (s == sessions.end() || !fits(w, *s->second))) return true;
  }
  return false;
}
/// To every device that gets our copies, or only to these. It stays in line until that device says
/// it has it.
void Link::send(const Clip &c, const std::vector<Bytes> *to) {
  if (!c.body->size && !c.big) return;  // nobody takes an empty one
  if (auto &files = c.big ? c.big : c.source) mine[c.id] = *files;
  std::vector<Bytes> ids;
  if (to)
    ids = *to;
  else
    for (auto &d : circle.devices)
      if (!d.muted) ids.push_back(d.id);
  for (auto &id : ids) {
    auto &line = waiting[id];
    if (std::any_of(line.begin(), line.end(), [&](auto &w) { return w.id == c.id; })) continue;
    line.push_back(c);
    sessions.count(id) ? flush(id) : wake(id);
  }
  keepAwake(5000);  // the next copy often comes soon
  changed();
}
/// Only what is still in the history can still leave.
void Link::keepWaiting(const std::vector<Clip> &kept) {
  for (auto &[id, line] : waiting) {
    Bytes sending = sessions.count(id) ? sessions[id]->sending : "";
    std::erase_if(line, [&](auto &w) {
      return w.id != sending &&
             std::none_of(kept.begin(), kept.end(), [&](auto &k) { return k.same(w); });
    });
  }
  std::erase_if(mine, [&](auto &m) {
    return std::none_of(kept.begin(), kept.end(),
                        [&](auto &k) { return k.big == m.second || k.source == m.second; });
  });
  std::erase_if(offered, [&](auto &o) {
    return std::none_of(kept.begin(), kept.end(), [&](auto &k) { return k.id == o.first; });
  });
}
void Link::flush(const Bytes &id) {
  auto i = sessions.find(id);
  auto &line = waiting[id];
  if (i == sessions.end() || !i->second->sending.empty()) return;
  S s = i->second;
  // small ones first, so that a text does not wait behind photos; the newest first in both
  auto rank = [&](const Clip &c) {
    bool isOffer = c.big || (c.source && s->takesBig);
    size_t size = 21 + (c.name.empty() ? 0 : 1 + c.name.size()) + (isOffer ? 0 : c.body->size);
    return std::tuple(!fits(c, *s), !isOffer && size > 256 << 10, -c.date);
  };
  auto next = std::min_element(line.begin(), line.end(),
                               [&](auto &a, auto &b) { return rank(a) < rank(b); });
  if (next == line.end() || !fits(*next, *s)) return;
  Clip c = *next;
  s->sending = c.id;
  Bytes wire = c.wire(s->takesBig);
  s->post(ClipMsg, wire);
  std::weak_ptr<Session> w = s;
  auto done = [w, id = c.id] {
    auto s = w.lock();
    return !s || s->sending != id;
  };
  s->pipe->closeAfter(5000 + 4000 * int64_t(wire.size() >> 20), done, 3000);
}
static void smallTalk(std::shared_ptr<Session> s) {
  s->talks = s->isUsed && !s->pipe->closed && steadyMs() < s->talksUntil;
  if (!s->talks) return;
  if (s->sending.empty()) s->post(Ping, "\5");
  after(100, [s] { smallTalk(s); });
}
/// The Wi-Fi of a phone naps between messages, and a copy then waits a tenth of a second for it.
/// Small talk keeps it awake: only around a copy, and only while somebody looks at that phone.
void Link::keepAwake(int64_t ms) {
  for (auto &[id, s] : std::map(sessions)) {
    s->talksUntil = std::max(s->talksUntil, steadyMs() + ms);
    if (!s->talks) smallTalk(s);
  }
}
/// Somebody uses this computer, and may be about to ask for a login code.
void Link::wakePhones() {
  for (auto &[id, s] : std::map(sessions))
    if (s->dozes) s->post(Ping);
}
/// Notice a device that left without saying so, and look again for the ones that are away.
void Link::check() {
  for (auto &[id, s] : std::map(sessions))
    ping(id, s);
  for (auto &d : std::vector(circle.devices))
    wake(d.id);
}
void Link::networkChanged() {
  after(1000, [this, n = ++changes] {
    if (n != changes || listener == Sock(-1)) return;
    for (auto &d : std::vector(circle.devices))
      again(d.id);
    check();
  });
}
void Link::ping(const Bytes &id, S s) {
  int64_t asked = steadyMs();
  std::weak_ptr<Session> w = s;
  s->pipe->heard = asked - 1;
  s->post(Ping);
  s->pipe->closeAfter(3000, [w, asked] {
    auto s = w.lock();
    return !s || s->pipe->heard >= asked || !s->sending.empty();
  });
  after(700, [this, id, w, asked] {
    auto s = w.lock();
    auto i = sessions.find(id);
    if (s && i != sessions.end() && i->second == s && s->pipe->heard < asked && s->sending.empty())
      redial(id, asked);
  });
}
/// Quitting: tell the others, or they think we are still there.
void Link::stop() {
  leaving = true;
  callers.clear();
  stopAll();
  if (listener != Sock(-1)) {
    closeSock(listener);
    listener = listenSock = Sock(-1);
  }
  for (auto &[id, s] : std::map(sessions))
    s->pipe->close();
}

#ifdef __GLIBCXX__
// What only makes the program bigger: the names of types, for a crash that nobody would see.
namespace __gnu_cxx {
void __verbose_terminate_handler() {
  abort();
}
}  // namespace __gnu_cxx
#endif
