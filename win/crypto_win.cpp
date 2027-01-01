#include "win.h"
#include <bcrypt.h>
static UCHAR *U(const Bytes &b) {
  return (UCHAR *)b.data();
}
static void ok(NTSTATUS s, const char *what) {
  if (s < 0) throw Bad(what);
}
Bytes randomBytes(size_t n) {
  Bytes b(n, 0);
  if (BCryptGenRandom(nullptr, U(b), ULONG(n), BCRYPT_USE_SYSTEM_PREFERRED_RNG) < 0) abort();
  return b;
}
Bytes sha256(std::string_view d) {
  Bytes o(32, 0);
  ok(BCryptHash(BCRYPT_SHA256_ALG_HANDLE, nullptr, 0, PUCHAR(d.data()), ULONG(d.size()), U(o), 32),
     "hash");
  return o;
}

struct Handle {
  BCRYPT_KEY_HANDLE h = nullptr;
  ~Handle() {
    if (h) BCryptDestroyKey(h);
  }
};
static Bytes blob(ULONG magic, const Bytes &pub, const Bytes &secret = "") {
  if (pub.size() != 65 || pub[0] != 4) throw Bad("key");
  BCRYPT_ECCKEY_BLOB head{magic, 32};
  return Bytes((char *)&head, sizeof head) + pub.substr(1) + secret;
}
Key newKey() {
  Handle k;
  ok(BCryptGenerateKeyPair(BCRYPT_ECDH_P256_ALG_HANDLE, &k.h, 256, 0), "new key");
  ok(BCryptFinalizeKeyPair(k.h, 0), "new key");
  Bytes b(256, 0);
  ULONG n;
  ok(BCryptExportKey(k.h, nullptr, BCRYPT_ECCPRIVATE_BLOB, U(b), 256, &n, 0), "export");
  return {b.substr(8 + 64, 32), '\4' + b.substr(8, 64)};
}
Bytes ecdh(const Key &mine, const Bytes &theirs) {
  Handle a, b;
  Bytes x = blob(BCRYPT_ECDH_PRIVATE_P256_MAGIC, mine.pub, mine.secret),
        y = blob(BCRYPT_ECDH_PUBLIC_P256_MAGIC, theirs);
  ok(BCryptImportKeyPair(BCRYPT_ECDH_P256_ALG_HANDLE, nullptr, BCRYPT_ECCPRIVATE_BLOB, &a.h, U(x),
                         ULONG(x.size()), 0),
     "my key");
  ok(BCryptImportKeyPair(BCRYPT_ECDH_P256_ALG_HANDLE, nullptr, BCRYPT_ECCPUBLIC_BLOB, &b.h, U(y),
                         ULONG(y.size()), 0),
     "their key");
  BCRYPT_SECRET_HANDLE s;
  ok(BCryptSecretAgreement(a.h, b.h, &s, 0), "agreement");
  Bytes o(32, 0);
  ULONG n = 0;
  auto r = BCryptDeriveKey(s, BCRYPT_KDF_RAW_SECRET, nullptr, U(o), 32, &n, 0);
  BCryptDestroySecret(s);
  ok(r, "secret");
  if (n != 32) throw Bad("secret");
  return Bytes(o.rbegin(), o.rend());  // Windows gives it back to front
}
static Bytes aes(bool seal, const Bytes &key, uint64_t n, const char *in, size_t size, Bytes &tag) {
  Handle k;
  ok(BCryptGenerateSymmetricKey(BCRYPT_AES_GCM_ALG_HANDLE, &k.h, nullptr, 0, U(key), 32, 0), "aes");
  UCHAR nonce[12] = {};
  for (int i = 12; i-- > 4; n >>= 8)
    nonce[i] = UCHAR(n);
  BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO m;
  BCRYPT_INIT_AUTH_MODE_INFO(m);
  m.pbNonce = nonce;
  m.cbNonce = 12;
  m.pbTag = U(tag);
  m.cbTag = 16;
  Bytes out(size, 0);
  ULONG w = 0;
  ok(seal
         ? BCryptEncrypt(k.h, (UCHAR *)in, ULONG(size), &m, nullptr, 0, U(out), ULONG(size), &w, 0)
         : BCryptDecrypt(k.h, (UCHAR *)in, ULONG(size), &m, nullptr, 0, U(out), ULONG(size), &w, 0),
     "seal");
  return out;
}
Bytes aesSeal(const Bytes &key, uint64_t n, const Bytes &p) {
  Bytes tag(16, 0), o = aes(true, key, n, p.data(), p.size(), tag);
  return o += tag;
}
Bytes aesOpen(const Bytes &key, uint64_t n, const Bytes &s) {
  if (s.size() <= 16) throw Bad("short");
  Bytes tag = s.substr(s.size() - 16);
  return aes(false, key, n, s.data(), s.size() - 16, tag);
}
bool signedBy(const Bytes &pub, const Bytes &data, const Bytes &sig) {
  if (sig.size() != 64) return false;
  Handle k;
  Bytes b = blob(BCRYPT_ECDSA_PUBLIC_P256_MAGIC, pub), h = sha256(data);
  return BCryptImportKeyPair(BCRYPT_ECDSA_P256_ALG_HANDLE, nullptr, BCRYPT_ECCPUBLIC_BLOB, &k.h,
                             U(b), ULONG(b.size()), 0) >= 0 &&
         BCryptVerifySignature(k.h, nullptr, U(h), 32, U(sig), 64, 0) >= 0;
}
