// The Windows connection code, running on the Mac without a window, driven through stdin. Tests
// only.
#include "../core.h"
#include "../update.h"
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iostream>
#include <openssl/core_names.h>
#include <openssl/ec.h>
#include <openssl/ecdsa.h>
#include <openssl/evp.h>
#include <openssl/param_build.h>
#include <openssl/rand.h>
#include <poll.h>
#include <sstream>
#include <unistd.h>

// ---- crypto, with OpenSSL instead of Windows
static auto U(const Bytes &b) {
  return reinterpret_cast<const unsigned char *>(b.data());
}
static auto U(Bytes &b) {
  return reinterpret_cast<unsigned char *>(b.data());
}
Bytes randomBytes(size_t n) {
  Bytes b(n, 0);
  RAND_bytes(U(b), int(n));
  return b;
}
Bytes sha256(const Bytes &d) {
  Bytes o(32, 0);
  EVP_Digest(d.data(), d.size(), U(o), nullptr, EVP_sha256(), nullptr);
  return o;
}
Key newKey() {
  EVP_PKEY *k = EVP_EC_gen("P-256");
  Key out;
  out.pub.resize(65);
  size_t n;
  EVP_PKEY_get_octet_string_param(k, OSSL_PKEY_PARAM_PUB_KEY, U(out.pub), 65, &n);
  BIGNUM *d = nullptr;
  EVP_PKEY_get_bn_param(k, OSSL_PKEY_PARAM_PRIV_KEY, &d);
  out.secret.resize(32);
  BN_bn2binpad(d, U(out.secret), 32);
  BN_free(d);
  EVP_PKEY_free(k);
  return out;
}
static EVP_PKEY *load(const Bytes &pub, const Bytes *secret) {
  auto *b = OSSL_PARAM_BLD_new();
  OSSL_PARAM_BLD_push_utf8_string(b, "group", "P-256", 0);
  OSSL_PARAM_BLD_push_octet_string(b, "pub", pub.data(), pub.size());
  BIGNUM *d = secret ? BN_bin2bn(U(*secret), 32, nullptr) : nullptr;
  if (d) OSSL_PARAM_BLD_push_BN(b, "priv", d);
  auto *p = OSSL_PARAM_BLD_to_param(b);
  auto *c = EVP_PKEY_CTX_new_from_name(nullptr, "EC", nullptr);
  EVP_PKEY *k = nullptr;
  EVP_PKEY_fromdata_init(c);
  if (EVP_PKEY_fromdata(c, &k, d ? EVP_PKEY_KEYPAIR : EVP_PKEY_PUBLIC_KEY, p) <= 0)
    throw Bad("key");
  return k;
}
Bytes ecdh(const Key &m, const Bytes &t) {
  auto *a = load(m.pub, &m.secret), *b = load(t, nullptr);
  auto *c = EVP_PKEY_CTX_new(a, nullptr);
  EVP_PKEY_derive_init(c);
  if (EVP_PKEY_derive_set_peer(c, b) <= 0) throw Bad("peer");
  Bytes o(32, 0);
  size_t n = 32;
  EVP_PKEY_derive(c, U(o), &n);
  return o;
}
bool signedBy(const Bytes &pub, const Bytes &data, const Bytes &sig) {
  if (pub.size() != 65 || sig.size() != 64) return false;
  auto *s = ECDSA_SIG_new();
  ECDSA_SIG_set0(s, BN_bin2bn(U(sig), 32, nullptr), BN_bin2bn(U(sig) + 32, 32, nullptr));
  unsigned char *der = nullptr;
  int n = i2d_ECDSA_SIG(s, &der);
  auto *k = load(pub, nullptr);
  auto *c = EVP_MD_CTX_new();
  EVP_DigestVerifyInit(c, nullptr, EVP_sha256(), nullptr, k);
  bool ok = EVP_DigestVerify(c, der, size_t(n), U(data), data.size()) == 1;
  EVP_MD_CTX_free(c);
  EVP_PKEY_free(k);
  OPENSSL_free(der);
  ECDSA_SIG_free(s);
  return ok;
}
static Bytes nonce(uint64_t n) {
  Bytes b(12, 0);
  for (int i = 12; i-- > 4; n >>= 8)
    b[i] = char(n);
  return b;
}
Bytes aesSeal(const Bytes &k, uint64_t n, const Bytes &p) {
  auto *c = EVP_CIPHER_CTX_new();
  Bytes iv = nonce(n), o(p.size() + 16, 0);
  int w;
  EVP_EncryptInit_ex(c, EVP_aes_256_gcm(), nullptr, U(k), U(iv));
  EVP_EncryptUpdate(c, U(o), &w, U(p), int(p.size()));
  EVP_EncryptFinal_ex(c, U(o) + w, &w);
  EVP_CIPHER_CTX_ctrl(c, EVP_CTRL_GCM_GET_TAG, 16, U(o) + p.size());
  EVP_CIPHER_CTX_free(c);
  return o;
}
Bytes aesOpen(const Bytes &k, uint64_t n, const Bytes &s) {
  if (s.size() <= 16) throw Bad("short");
  size_t len = s.size() - 16;
  auto *c = EVP_CIPHER_CTX_new();
  Bytes iv = nonce(n), o(len, 0), tag = s.substr(len);
  int w;
  EVP_DecryptInit_ex(c, EVP_aes_256_gcm(), nullptr, U(k), U(iv));
  EVP_DecryptUpdate(c, U(o), &w, U(s), int(len));
  EVP_CIPHER_CTX_ctrl(c, EVP_CTRL_GCM_SET_TAG, 16, U(tag));
  int ok = EVP_DecryptFinal_ex(c, U(o) + w, &w);
  EVP_CIPHER_CTX_free(c);
  if (ok <= 0) throw Bad("seal");
  return o;
}

// ---- the app's side
static std::set<Sock> socks;
void watch(Sock s) {
  socks.insert(s);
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
static int selfTest() {
  auto look = [](const char *s) { return Clip(false, s).look; };
  check(look("#2F6FED") == Look::color && Clip(false, "#2F6FED").rgb == 0x2F6FED, "colour");
  check(look("https://a.b/c") == Look::link && look("github.com/x") == Look::link &&
            look("and/or") == Look::text && look("a link https://a.b") == Look::text,
        "link");
  check(look("npm run build") == Look::code && look("if (a) {") == Look::code &&
            look("14 Hill Road") == Look::text && look("") == Look::text,
        "code");
  // the same names as in CoreTests.swift and WireTest.kt
  for (auto [name, safe] :
       std::vector<std::pair<Bytes, Bytes>>{{"Tax 2026.pdf", "Tax 2026.pdf"},
                                            {".env", ".env"},
                                            {"..", "File"},
                                            {"", "File"},
                                            {"../a/b.txt", ".._a_b.txt"},
                                            {"a:b?.pdf ", "a_b_.pdf"},
                                            {"a. . ", "a"},
                                            {"a‮gpj.exe", "agpj.exe"},
                                            {"नमस्ते 👋.md", "नमस्ते 👋.md"},
                                            {Bytes(300, 'x') + ".pdf", Bytes(176, 'x') + ".pdf"}})
    check(fileName(name) == safe, name.c_str());
  Clip pdf = Clip::parse(Clip(false, "%PDF", "", "", 0, "a/b.pdf").wire(), "Mac");
  check(pdf.look == Look::file && pdf.title == "a_b.pdf" && pdf.text() == "%PDF", "a file");
  check(Clip(false, "%PDF", "", "", 0, "a_b.pdf").same(pdf) && !Clip(false, "%PDF").same(pdf),
        "the same file");
  check(Clip(false, "https://www.a.b/c  d\n e").title == "a.b/c d e", "title");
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
  for (Bytes bad : {Bytes(16, 1) + Bytes(4, 0) + "\1\xff\xfe", Bytes(16, 1) + Bytes(4, 0) + "\4hi",
                    Bytes("x"), Bytes(20, 1) + Bytes("\3\0a", 3), Bytes(20, 1) + "\3\3a.b"})
    try {
      Clip::parse(bad, "");
      check(false, "bad clip");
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
  Bytes list = file("test.txt"), key = unhex(file("test.key")), bad = list;
  bad[bad.size() - 5] ^= 1;
  check(newer(list, key, "mac", 1) && newer(list, key, "mac", 1)->version == "0.2", "update found");
  check(!newer(list, key, "mac", 2), "not newer");
  check(!newer(list, key, "windows", 1), "not https");
  check(!newer(bad, key, "mac", 1), "changed on the way");
  check(!newer(list, newKey().pub, "mac", 1), "another key");
  for (size_t n : {0, 1, 40, 128, 129, 140})
    check(!newer(list.substr(0, n), key, "mac", 1), "cut off");
  puts("self test ok");
  return 0;
}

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
  Bytes board = "-";
  auto put = [&](const Clip &c) {
    Bytes sum = hex(sha256(c.text())).substr(0, 12);
    board = c.image ? "image " + sum : c.name.empty() ? c.text() : c.name + " " + sum;
  };
  std::map<Bytes, Found> near;
  link.save = [&](const Circle &c) { std::ofstream(file) << c.save(); };
  link.arrived = [&](const Clip &c) {
    history.add(c);
    if (history.clips[0].id == c.id && !c.late) put(c);
  };
  link.start();
  std::string typed;
  bool over = false;
  auto obey = [&](const Bytes &line) {
    size_t sp = line.find(' ');
    Bytes word = line.substr(0, sp), rest = sp == Bytes::npos ? "" : line.substr(sp + 1);
    auto named = [&](auto act) {
      for (auto &d : std::vector(link.circle.devices))
        if (d.name == rest) act(d);
    };
    auto copy = [&](Clip c) {
      history.add(c);
      link.send(c);
      put(c);
    };
    if (word == "meet") {
      std::stringstream s(rest);
      Bytes id, name;
      int port, kind;
      s >> id >> port >> kind;
      std::getline(s >> std::ws, name);
      id = unhex(id);
      std::erase_if(near, [&](auto &f) { return f.second.name == name; });  // it has a new id
      near[id] = {id, name, Kind(kind), "127.0.0.1", uint16_t(port)};
      link.around(near);
    }
    if (word == "pair") link.startPairing();
    if (word == "tap")
      for (auto &f : link.found())
        if (f.name == rest) link.pair(f.id);
    if (word == "yes") link.confirm();
    if (word == "close") link.stopPairing();
    if (word == "copy") copy(Clip(false, rest));
    if (word == "copyimage" || word == "copyfile") {
      std::ifstream f(rest);
      std::stringstream s;
      s << f.rdbuf();
      bool image = word == "copyimage";
      copy(Clip(image, s.str(), "", "", 0, image ? "" : rest.substr(rest.rfind('/') + 1)));
    }
    if (word == "sendto")
      named([&](auto &d) {
        std::vector<Bytes> to{d.id};
        link.send(history.clips[0], &to);
      });
    if (word == "mute") named([&](auto &d) { link.mute(d.id, !d.muted); });
    if (word == "remove") named([&](auto &d) { link.forget(d.id); });
    if (word == "check") link.check();
    printf("%s | port %d | id %s | pairing %d %s%s | found [", word.c_str(), link.circle.port,
           hex(link.circle.id).c_str(), link.pairing,
           link.pairing == Link::comparing ? link.code.c_str() : "", link.agreed ? " agreed" : "");
    for (auto &f : link.found())
      printf("\"%s\" ", f.name.c_str());
    printf("] | devices [");
    for (auto &d : link.circle.devices)
      printf("\"%s%s\" ", d.name.c_str(), link.isNear(d.id) ? "" : " away");
    int waiting = 0;
    for (auto &c : history.clips)
      waiting += link.isWaiting(c);
    printf("] | rows [");
    for (auto &c : history.clips)
      printf("\"%s\" ", c.title.c_str());
    printf("] | waiting %d | board %s\n", waiting, board.c_str());
  };
  while (!over) {
    std::vector<pollfd> p{{0, POLLIN, 0}};
    for (Sock s : socks)
      p.push_back({s, POLLIN, 0});
    int64_t next = runTimers();
    poll(p.data(), nfds_t(p.size()),
         int(next < 0 || next > 20 ? 20 : next));  // 20 ms: also tries what still has to be written
    for (size_t i = 1; i < p.size(); i++)
      if (p[i].revents & POLLNVAL)
        socks.erase(p[i].fd);  // first: the number may be in use again after the next line
    for (size_t i = 1; i < p.size(); i++)
      if (!(p[i].revents & POLLNVAL)) ready(p[i].fd);
    if (p[0].revents) {
      char b[4096];
      auto got = read(0, b, sizeof b);
      if (got <= 0) break;
      typed.append(b, size_t(got));
      for (size_t at; (at = typed.find('\n')) != Bytes::npos;) {
        obey(typed.substr(0, at));
        typed.erase(0, at + 1);
      }
    }
  }
  link.stop();
}
