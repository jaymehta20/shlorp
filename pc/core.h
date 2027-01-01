// Who your devices are, how they talk, and what was copied. Described in ../PROTOCOL.md; the same
// rules as mac/Sources/Core. Knows nothing about windows or drawing, so it also builds on the Mac,
// where test/ runs it against the real Mac app.
#pragma once
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>
#ifdef _WIN32
#include <winsock2.h>
using Sock = SOCKET;
#else
using Sock = int;
#endif

using Bytes = std::string;
using Do = std::function<void()>;
struct Bad : std::runtime_error {
  using runtime_error::runtime_error;
};

// ---- crypto_win.cpp, and ../linux/crypto.cpp for Linux and the tests on a Mac
struct Key {
  Bytes secret, pub;
};  // 32 bytes, 65 bytes
Key newKey();
Bytes ecdh(const Key &mine, const Bytes &theirPub);
Bytes sha256(const Bytes &);
Bytes randomBytes(size_t);
Bytes aesSeal(const Bytes &key, uint64_t n, const Bytes &plain);
Bytes aesOpen(const Bytes &key, uint64_t n, const Bytes &sealed);  // throws when it was touched
bool signedBy(const Bytes &pub, const Bytes &data, const Bytes &signature);  // P-256, 64 bytes
Bytes hkdf(const Bytes &secret, const Bytes &salt, const Bytes &info, size_t count = 32);
Bytes pairingCode(const Bytes &shared, const Bytes &transcript);

// ---- given by the app
void watch(Sock);  // from now on call ready(s) when something can be read or written
bool containsText(const Bytes &text, const Bytes &words);  // both UTF-8, capitals do not matter
struct Blob {
  const char *data = nullptr;
  size_t size = 0;
  Do free;
  ~Blob() {
    if (free) free();
  }
};
std::shared_ptr<Blob> keep(
    Bytes);  // big ones go to a file that is deleted at once, so the history costs no memory

// ---- time: everything runs on one thread
int64_t steadyMs();
int64_t wallMs();
void after(int64_t ms, Do);
int64_t runTimers();  // does what is due; how long until the next one, or -1
void ready(Sock);

// ---- copies
constexpr size_t maxClip = 64 << 20, maxFiles = 500;
/// secret: a key or a card number. Shown as dots, and only sent by hand.
enum class Look { text, link, code, image, file, color, secret };
struct File {
  Bytes name, data;
};
struct Clip {
  /// One of several files that were copied at once: a part of the body.
  struct Part {
    Bytes name;  // safe, and no two are the same
    size_t at, size;
  };
  Bytes id;
  bool image = false;
  std::shared_ptr<Blob> body;
  Bytes from;  // the device it came from, empty for this one
  int64_t date = 0;
  Look look = Look::text;
  uint32_t rgb = 0;
  Bytes title;
  Bytes name;  // only one file has one
  std::vector<Part> parts;
  bool late = false;  // it waited at another computer for so long that nobody expects it any more
  Clip() = default;
  Clip(bool image, Bytes data, Bytes from = "", Bytes id = "", int64_t date = 0, Bytes name = "");
  /// Two files or more. Throws when there is something wrong with them.
  static Clip several(Bytes packed, Bytes from = "", Bytes id = "", int64_t date = 0);
  static Bytes pack(const std::vector<File> &);
  std::vector<Part> files() const;  // also when it is only one
  Bytes inside(const Part &p) const { return Bytes(body->data + p.at, p.size); }
  bool same(const Clip &o) const;
  Bytes text() const { return Bytes(body->data, body->size); }
  Bytes opens() const;  // the page or the email this is the address of
  bool isCode() const;  // four to eight digits: from a phone that is a login code
  Bytes wire() const;
  /// began: when its first byte came in. A photo can take seconds, and what was copied meanwhile is
  /// newer.
  static Clip parse(const Bytes &wire, const Bytes &from, int64_t began = wallMs());
  /// For the disk, so that it is still there after a restart. Only this device can open it.
  Bytes seal(const Bytes &key) const;
  static Clip unseal(const Bytes &sealed, const Bytes &key);

 private:
  Bytes bytes() const;  // its type and what is in it
  static Clip read(Bytes, const Bytes &from, const Bytes &id, int64_t date);
};
Bytes hidden(const Bytes &text);  // what the list shows instead of a secret, or nothing
Bytes clean(const Bytes &text);   // a link without what only follows you around
struct History {
  std::vector<Clip> clips;  // newest first
  size_t maxCount = 100, maxBytes = 128 << 20;
  void add(const Clip &);
  void remove(const Bytes &id);
  std::vector<Clip> search(const Bytes &words) const;
};

// ---- devices
enum Kind : uint8_t { mac = 1, windows = 2, phone = 3 };  // Linux says windows too
struct Device {
  Bytes id, key;
  Kind kind;
  Bytes name, host;
  uint16_t port = 0;
  bool muted = false;  // our copies do not go there by themselves; only this device knows
  bool operator==(const Device &) const = default;
};
struct Circle {
  Bytes id = randomBytes(16);
  Key key = newKey();
  std::vector<Device> devices;
  std::set<Bytes> removed;
  uint16_t port = 0;
  const Device *find(const Bytes &id) const;
  Bytes roster() const;
  Bytes historyKey() const { return hkdf(key.secret, id, "shlorp2 history"); }
  struct News {
    std::vector<Device> fresh;
    std::vector<Bytes> gone;
    bool me = false;
  };
  News merge(const Bytes &roster);
  Bytes save() const;
  static std::optional<Circle> load(const Bytes &);
};
struct Found {
  Bytes id, name;
  Kind kind;
  Bytes host;
  uint16_t port;
  bool operator==(const Found &) const = default;
};

struct Pipe;
struct Session;
/// Finds your devices, pairs with new ones, stays connected to all of them, and makes sure every
/// copy arrives.
struct Link {
  enum Pairing { off, looking, asking, comparing };
  Circle circle;
  Pairing pairing = off;
  Bytes askingName, code;
  bool unanswered = false;  // the last one we asked: a firewall there may be in the way
  bool agreed = false;

  std::function<void()> changed = [] {};
  std::function<void(const Circle &)> save = [](const Circle &) {};
  std::function<void(const Clip &)> arrived = [](const Clip &) {};
  std::function<void(const Device &)> joined = [](const Device &) {};
  Do announce = [] {};  // the id or the port is new: tell the network

  Link(Circle c, Bytes name, Kind kind) : circle(std::move(c)), name(std::move(name)), kind(kind) {}
  void start();
  void stop();
  void accept(Sock);
  void around(std::map<Bytes, Found>);  // what is on the network now
  std::vector<Found> found() const;

  void startPairing();
  void stopPairing();
  void pair(const Bytes &id);
  void confirm() {
    if (auto act = agree) act();
  }

  void forget(const Bytes &id);
  void mute(const Bytes &id, bool on);
  bool isNear(const Bytes &id) const { return sessions.count(id); }
  bool isWaiting(const Clip &) const;
  void send(const Clip &, const std::vector<Bytes> *to = nullptr);
  void keepWaiting(const std::vector<Clip> &kept);
  void check();
  void wakePhones();
  void keepAwake(int64_t ms);

 private:
  using P = std::shared_ptr<Pipe>;
  using S = std::shared_ptr<Session>;
  struct Caller {
    int tries = 0, turn = 0;
    bool busy = false, hurry = false;
    P pipe;
  };
  Bytes name;
  Kind kind;
  Sock listener = Sock(-1);
  std::map<Bytes, S> sessions;
  std::map<Bytes, std::vector<Clip>> waiting;
  std::map<Bytes, Caller> callers;
  std::map<Bytes, Found> nearby;
  std::vector<Bytes> seen;
  std::vector<P> strangers;
  int askTurn = 0, guesses = 0;
  Bytes askingId;
  P pairingPipe;
  Do agree;

  Bytes hello() const;
  void set(Pairing);
  void ask(Found, int turn);
  void answerPair(P, Bytes id);
  void compare(P, Bytes id, Bytes shared, Bytes transcript, bool called);
  void keep(const Bytes &id);
  void call(const Bytes &id);
  void nap(const Bytes &id);
  void wake(const Bytes &id);
  void callBack(const Bytes &id);
  bool weCall(const Device &) const;
  std::optional<std::pair<Bytes, uint16_t>> where(const Bytes &id) const;
  void answerSession(P, Bytes id, Bytes key);
  void run(S, Bytes id, Bytes key, Do known = [] {});
  void ping(S);
  void heard(const Bytes &roster);
  void drop(Bytes id);
  void rosterChanged();
  void flush(const Bytes &id);
};
Bytes tidy(Bytes name);
Bytes fileName(const Bytes &);  // safe on every system: it can come from another device
bool isText(const Bytes &);     // UTF-8
Bytes hex(const Bytes &);
Bytes unhex(const Bytes &);
