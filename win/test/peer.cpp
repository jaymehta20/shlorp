// The Windows connection code, running on the Mac without a window, driven through stdin. Tests
// only.
#include "big.h"
#include "pipe.h"
#include "../../test/door.h"
#include "update.h"
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <mutex>
#include <poll.h>
#include <sstream>
#include <unistd.h>

// ---- the app's side
static std::set<Sock> socks;
void watch(Sock s) {
  socks.insert(s);
}
void unwatch(Sock s) {
  socks.erase(s);
}
static std::mutex lock;
static std::vector<Do> posted;
static int bell[2];
void post(Do act) {
  std::lock_guard guard(lock);
  posted.push_back(std::move(act));
  if (write(bell[1], "!", 1) < 0) abort();
}
static void doPosted() {
  char all[64];
  if (read(bell[0], all, sizeof all) < 0) abort();
  std::vector<Do> now;
  {
    std::lock_guard guard(lock);
    now.swap(posted);
  }
  for (auto &act : now)
    if (act) act();
}
bool containsText(const Bytes &t, const Bytes &w) {
  return strcasestr(t.c_str(), w.c_str());
}
std::shared_ptr<Blob> keep(Bytes b) {
  auto o = std::make_shared<Blob>();
  auto *own = new Bytes(std::move(b));
  o->data = own->data();
  o->size = own->size();
  o->free = [own] { delete own; };
  return o;
}

static void check(bool ok, const char *what) {
  if (!ok) {
    printf("FAIL %s\n", what);
    exit(1);
  }
}
/// The examples that every system shares.
static void copies() {
  std::ifstream file(std::filesystem::path(__FILE__).parent_path() / "../../test/copies.txt");
  int count = 0;
  for (Bytes line; std::getline(file, line);) {
    std::erase(line, '~');
    if (line.starts_with("#") || line.starts_with("call")) continue;
    std::vector<Bytes> part(1);
    for (char c : line)
      c == '\t' ? part.emplace_back() : (part.back() += c, part.back());
    Clip c(false, part[1]);
    bool secret = c.look == Look::secret;
    check(part[0] == "secret"  ? secret && c.title == part[2]
          : part[0] == "plain" ? !secret
          : part[0] == "clean" ? clean(part[1]) == part[2]
                               : part[0] == "open" && c.opens() == part[2],
          line.c_str());
    count++;
  }
  check(count > 30, "the examples are there");
  for (const char *often : {"sk-", "eyJ", "a ", "1 ", "AIza-", "https://a.b/?utm_x&", "-"}) {
    Bytes text;
    while (text.size() < 2 << 20)
      text += often;
    int64_t began = steadyMs();
    Clip(false, clean(text));
    check(steadyMs() - began < 200, "a long text is quick");
  }
}
/// The same as in BigTests.swift.
static void bigThings() {
  Bytes root = (std::filesystem::temp_directory_path() / ("big-" + hex(randomBytes(4)))).string();
  std::filesystem::create_directories(root + "/Trip/empty");
  auto write = [&](const Bytes &name, const Bytes &what) {
    std::ofstream(root + "/" + name) << what;
  };
  write("Trip/a.txt", "one");
  write("Trip/nothing", "");
  Bytes long_ = randomBytes(1'300'000);
  write("Trip/b.bin", long_);
  write("Trip/c.txt", "three");
  std::filesystem::create_symlink("/etc/hosts", root + "/Trip/link");
  Tree tree({root + "/Trip"});
  check(tree.entries.size() == 6 && tree.size == 1'300'008 && tree.pieces() == 3, "a folder");
  auto big = Big::of({root + "/Trip"});
  check(big && big->name == "Trip" && big->isFolder && big->size == tree.size, "what it is");
  Clip there = Clip::parse(Clip::offer(*big).wire(), "Mac");
  check(there.big && there.big->size == big->size && there.title == "Trip", "the offer");
  Clip sent = Clip::parse(Clip::offer(*big).again().wire(), "Mac");
  check(!there.isMeant() && sent.isMeant() && sent.same(there), "somebody pressed Send");

  // a picture that was a file: only its name goes out, and when it is sent it is still a file
  Clip photo(true, "\xff\xd8 picture");
  photo.source = Big{"IMG 1.jpg", photo.body->size, 1, false, {root + "/IMG 1.jpg"}};
  History theirs;
  theirs.add(Clip::parse(photo.wire(true), "Mac"));
  check(theirs.clips[0].big && theirs.clips[0].title == "IMG 1.jpg", "its name");
  Clip file = photo.again();
  check(photo.same(file) && !file.source && file.id != photo.id, "the same, once more");
  theirs.add(Clip::parse(photo.wire(true), "PC"));
  theirs.add(Clip::parse(file.wire(), "Mac"));
  check(theirs.clips.size() == 2 && theirs.clips[0].name == "IMG 1.jpg" &&
            theirs.clips[1].from == "PC",
        "it comes instead of its name");

  Bytes list = tree.wire(), to = root + "/to";
  std::filesystem::create_directories(to);
  write("to/Trip", "in the way");
  Source source(tree, 0);
  {
    Sink sink(Tree::parse(list), list, to);
    while (auto n = source.take()) {
      check(sink.firstMissing() == *n, "the first that is missing");
      sink.write(*n, source.read(*n));
    }
    check(sink.isFull() && sink.finish() == std::vector<Bytes>{to + "/Trip 2"}, "its own name");
  }
  std::ifstream f(to + "/Trip 2/b.bin", std::ios::binary);
  std::stringstream s;
  s << f.rdbuf();
  check(s.str() == long_, "what is in it");
  check(Tree({to + "/Trip 2"}).size == tree.size, "all of it");
  for (auto &e : Tree({to + "/Trip 2"}).entries)
    if (e.path.ends_with("a.txt")) check(e.changed == tree.entries[1].changed, "its date");
  write("Trip/b.bin", "changed");
  try {
    Source(tree, 0).read(1);
    check(false, "changed meanwhile");
  } catch (Bad &) {}
  { Sink(Tree::parse(list), list, to).write(0, Bytes(Tree::piece, 'x')); }
  check(namesIn(to).size() == 2, "nothing is left of half a folder");

  auto line = [](const Bytes &path, int size) {
    return be(path.size(), 2) + path + be(uint64_t(size), 8) + be(0, 8);
  };
  Tree odd = Tree::parse(line("../../x", 1) + line("a/b", 1) + line("A/B", 1) + line("/c", 1));
  check(odd.entries[0].path == "File/File/x" && odd.entries[1].path == "a/b" &&
            odd.entries[2].path == "a/B 2" && odd.entries[3].path == "c",
        "no name leads out");
  odd = Tree::parse(line(".env", 1) + line(".ENV", 1) + line("v1.5 a", 1) + line("V1.5 a", 1) +
                    line("b.c", 1) + line("B.c", 1));
  Bytes names;
  for (auto &e : odd.entries)
    names += e.path + "|";
  check(names == ".env|.ENV 2|v1.5 a|V1.5 a 2|b.c|B 2.c|", "numbers");
  for (Bytes bad : {Bytes(), line("a", 1).substr(0, 9), line("a/", 1), line("", 1), line("\xff", 1),
                    be(1, 2) + "a" + Bytes(16, '\xff')})
    try {
      Tree::parse(bad);
      check(false, "a bad list");
    } catch (Bad &) {}
  std::filesystem::remove_all(root);
}
static int selfTest() {
  auto look = [](const char *s) { return Clip(false, s).look; };
  check(look("#2F6FED") == Look::color && Clip(false, "#2F6FED").rgb == 0x2F6FED, "colour");
  check(look("https://a.b/c") == Look::link && look("github.com/x") == Look::link &&
            look("and/or") == Look::text && look("a link https://a.b") == Look::text,
        "link");
  check(look("npm run build") == Look::code && look("if (a) {") == Look::code &&
            look("14 Hill Road") == Look::text && look("") == Look::text,
        "code");
  // the same device names as in WireTest.kt
  auto times = [](int n, Bytes s) {
    Bytes all;
    while (n--)
      all += s;
    return all;
  };
  check(tidy("a\u007Fb\u0085c\u2028d\u202Ee\u2066f") == "abcdef", "a hidden name");
  check(tidy(times(50, "😀")) == times(30, "😀") &&
            tidy("ab" + times(30, "😀")) == "ab" + times(29, "😀"),
        "a long name");
  // the same names as in CoreTests.swift and WireTest.kt
  for (auto [name, safe] : std::vector<std::pair<Bytes, Bytes>>{
           {"Tax 2026.pdf", "Tax 2026.pdf"},
           {".env", ".env"},
           {"..", "File"},
           {"", "File"},
           {"../a/b.txt", ".._a_b.txt"},
           {"a:b?.pdf ", "a_b_.pdf"},
           {"a. . ", "a"},
           {"a‮gpj.exe", "agpj.exe"},
           {"नमस्ते 👋.md", "नमस्ते 👋.md"},
           {Bytes(300, 'x') + ".pdf", Bytes(176, 'x') + ".pdf"},
           {Bytes(175, 'x') + ".exe and twenty letters", Bytes(175, 'x') + ".exe"}})
    check(fileName(name) == safe, name.c_str());
  Clip pdf = Clip::parse(Clip(false, "%PDF", "", "", 0, "a/b.pdf").wire(), "Mac");
  check(pdf.look == Look::file && pdf.title == "a_b.pdf" && pdf.text() == "%PDF", "a file");
  check(Clip(false, "%PDF", "", "", 0, "a_b.pdf").same(pdf) && !Clip(false, "%PDF").same(pdf),
        "the same file");
  check(Clip(false, "https://www.a.b/c  d\n e").title == "a.b/c d e", "title");
  History tight;
  tight.maxBytes = 10;
  tight.add(Clip(false, "abcd", "", "", 1));
  tight.add(Clip(false, "ef", "", "", 3));
  tight.add(Clip(false, "too big to stay", "", "", 2));  // arrives late
  check(tight.clips.size() == 2 && tight.clips[1].title == "abcd", "only what does not fit leaves");
  History h;
  h.maxCount = 3;
  Clip a(false, "a", "", "", 1), b(false, "b", "", "", 2), c(false, "c", "", "", 3);
  h.add(a);
  h.add(c);
  h.add(b);
  check(h.clips[0].title == "c" && h.clips[1].title == "b", "late ones take their place");
  h.add(Clip(false, "a", "", "", 9));
  check(h.clips.size() == 3 && h.clips[0].title == "a", "again moves up");
  check(h.search(" B ").size() == 1, "search");
  h.add(Clip(false, "4242 4242 4242 4242", "", "", 10));
  check(h.search("4242 4242").empty(), "a secret is not found by what is in it");
  h.remove(h.clips[0].id);
  check(h.clips[0].title == "a", "one is deleted");
  copies();
  Circle me;
  me.port = 77;
  me.devices.push_back({randomBytes(16), newKey().pub, phone, "Pixel", "1.2.3.4", 5, true});
  me.removed.insert(randomBytes(16));
  auto back = Circle::load(me.save());
  check(back && back->id == me.id && back->devices == me.devices && back->removed == me.removed &&
            back->port == 77 && back->key.secret == me.key.secret,
        "saved and loaded");
  check(!Circle::load("nonsense") && !Circle::load(me.save().substr(0, 100)), "broken file");
  Circle other;
  auto n = other.merge(me.roster());
  check(n.fresh.size() == 1 && other.devices[0].muted == false, "roster");
  try {
    other.merge("\1short");
    check(false, "short roster");
  } catch (Bad &) {}
  check(fileName(Bytes(300, '\x80')) == "File", "a name that is not text");
  Bytes gone;
  for (int i = 0; i < 3000; i++)
    gone += '\0' + randomBytes(16);
  other.merge(gone + '\0' + me.devices[0].id);
  check(other.devices.empty() && other.roster().size() < 32 << 10, "the roster stays small");
  try {
    other.merge(gone + gone);
    check(false, "a huge roster");
  } catch (Bad &) {}
  for (Bytes bad : {Bytes(16, 1) + Bytes(4, 0) + "\1\xff\xfe", Bytes(16, 1) + Bytes(4, 0) + "\5hi",
                    Bytes("x"), Bytes(20, 1) + Bytes("\3\0a", 3), Bytes(20, 1) + "\3\3a.b"})
    try {
      Clip::parse(bad, "");
      check(false, "bad clip");
    } catch (Bad &) {}
  // several files, the same rules as in CoreTests.swift
  Clip some = Clip::several(Clip::pack({{"a.txt", "one"}, {"A.txt", ""}, {"../b", "two"}}));
  check(some.title == "3 files: a.txt, A 2.txt, .._b" && some.look == Look::file, "their names");
  Clip there = Clip::parse(some.wire(), "Mac");
  check(there.same(some) && there.inside(there.parts[2]) == "two", "several files");
  Bytes one("\1a\0\0\0\1x", 7), empty("\1a\0\0\0\0", 6), many;
  for (size_t i = 0; i <= maxFiles; i++)
    many += one;
  for (Bytes bad : {Bytes(), one, one + one.substr(0, 6), one + Bytes("\0\0\0\0\1x", 6),
                    empty + empty, one + "\1a\xff\xff\xff\xffx", one + "\11a", many})
    try {
      Clip::several(bad);
      check(false, "damaged files");
    } catch (Bad &) {}
  // and after a restart
  Bytes key = me.historyKey();
  for (Clip c : {some, pdf, Clip(true, "png", "Pixel"), Clip(false, "नमस्ते", "", "", 5)}) {
    Clip kept = Clip::unseal(c.seal(key), key);
    check(kept.same(c) && kept.id == c.id && kept.date == c.date && kept.from == c.from, "kept");
  }
  for (Bytes bad : {Bytes(), some.seal(key).substr(0, 60), some.seal(other.historyKey())})
    try {
      Clip::unseal(bad, key);
      check(false, "not ours");
    } catch (Bad &) {}
  Bytes sealed = aesSeal(Bytes(32, 7), 3, "hello");
  check(aesOpen(Bytes(32, 7), 3, sealed) == "hello", "seal");
  sealed[2] ^= 1;
  try {
    aesOpen(Bytes(32, 7), 3, sealed);
    check(false, "touched");
  } catch (Bad &) {}
  // the same list as the Mac (CoreTests.testUpdates) and Android (WireTest.updates)
  auto file = [](const char *n) {
    std::ifstream f(Bytes(__FILE__).substr(0, Bytes(__FILE__).rfind('/')) + "/../../release/" + n);
    std::stringstream s;
    s << f.rdbuf();
    return s.str();
  };
  key = unhex(file("test.key"));
  Bytes list = file("test.txt"), bad = list;
  bad[bad.size() - 5] ^= 1;
  check(newer(list, key, "mac", 1) && newer(list, key, "mac", 1)->version == "0.2", "update found");
  check(!newer(list, key, "mac", 2), "not newer");
  check(!newer(list, key, "windows", 1), "not https");
  check(!newer(bad, key, "mac", 1), "changed on the way");
  check(!newer(list, newKey().pub, "mac", 1), "another key");
  for (size_t n : {0, 1, 40, 128, 129, 140})
    check(!newer(list.substr(0, n), key, "mac", 1), "cut off");
  bigThings();
  puts("self test ok");
  return 0;
}

/// What the apps do with something big, without a window.
struct PeerDoor : Door {
  Bytes folder;
  std::vector<Bytes> here;
  const char *how = "-";
  PeerDoor(Link &link, History &history, Bytes f) : Door(link, history), folder(f) {
    link.ended = [this](const Bytes &, Ended e, std::vector<Bytes> paths) {
      static const char *all[] = {"here", "sent", "stopped", "gone", "noRoom", "failed"};
      how = all[int(e)];
      if (e == Ended::here) here = paths;
    };
  }
  void other(const Bytes &word, const Bytes &rest) override {
    if (word == "offer")
      if (auto big = Big::of({rest})) copy(Clip::offer(*big));
    if (word == "get") {
      how = "-";
      link.get(history.clips[0], folder + "/Downloads");
    }
    if (word == "stop") link.stopCarrying(history.clips[0].id);
    if (word == "cut")  // the lines for the bytes: they are the only ones that wait
      for (int s = 3; s < 256; s++)
        if (int how = fcntl(s, F_GETFL); how >= 0 && !(how & O_NONBLOCK)) shutdown(s, SHUT_RDWR);
  }
  Bytes more() override {
    auto p = history.clips.empty() ? std::nullopt : link.progress(history.clips[0].id);
    return " | progress " + (p ? std::to_string(p->done) : "-") + " | ended " + how + " | there [" +
           (here.empty() ? "" : here[0]) + "]";
  }
};
int main(int n, char **v) {
  if (n < 2) return selfTest();
  setvbuf(stdout, nullptr, _IOLBF, 0);
  Bytes file = Bytes(v[2]) + "/devices";
  Bytes saved;
  {
    std::ifstream f(file);
    std::stringstream s;
    s << f.rdbuf();
    saved = s.str();
  }
  auto c = Circle::load(saved);
  Link link(c ? *c : Circle(), v[1], windows);
  History history;
  PeerDoor door(link, history, v[2]);
  link.save = [&](const Circle &c) { std::ofstream(file) << c.save(); };
  link.start();
  if (pipe(bell)) return 1;
  while (true) {
    std::vector<pollfd> p{{0, POLLIN, 0}, {bell[0], POLLIN, 0}};
    for (Sock s : socks)
      p.push_back({s, POLLIN, 0});
    int64_t next = runTimers();
    poll(p.data(), nfds_t(p.size()),
         int(next < 0 || next > 20 ? 20 : next));  // 20 ms: also tries what still has to be written
    for (size_t i = 2; i < p.size(); i++)
      if (p[i].revents & POLLNVAL)
        socks.erase(p[i].fd);  // first: the number may be in use again after the next line
    for (size_t i = 2; i < p.size(); i++)
      if (!(p[i].revents & POLLNVAL)) ready(p[i].fd);
    if (p[1].revents) doPosted();
    if (p[0].revents && !door.read()) break;
  }
  link.stop();
}
