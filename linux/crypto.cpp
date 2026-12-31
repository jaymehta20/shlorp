// The cryptography of core.h, with OpenSSL. The tests of the Windows Core on a
// Mac use it too.
#include "../win/core.h"
#include <memory>
#include <openssl/core_names.h>
#include <openssl/ec.h>
#include <openssl/ecdsa.h>
#include <openssl/evp.h>
#include <openssl/param_build.h>
#include <openssl/rand.h>

template <auto free> struct Free {
  void operator()(auto *p) const { free(p); }
};
template <class T, auto free> using Own = std::unique_ptr<T, Free<free>>;
using Pkey = Own<EVP_PKEY, EVP_PKEY_free>;
using PkeyCtx = Own<EVP_PKEY_CTX, EVP_PKEY_CTX_free>;
using CipherCtx = Own<EVP_CIPHER_CTX, EVP_CIPHER_CTX_free>;
using Number = Own<BIGNUM, BN_clear_free>;

static auto raw(const Bytes &b) {
  return reinterpret_cast<const unsigned char *>(b.data());
}
static auto raw(Bytes &b) {
  return reinterpret_cast<unsigned char *>(b.data());
}
static void must(bool ok) {
  if (!ok)
    throw Bad("crypto");
}

Bytes randomBytes(size_t n) {
  Bytes b(n, 0);
  if (RAND_bytes(raw(b), int(n)) != 1)
    abort(); // never go on with a key that can be guessed
  return b;
}
Bytes sha256(const Bytes &d) {
  Bytes o(32, 0);
  must(EVP_Digest(d.data(), d.size(), raw(o), nullptr, EVP_sha256(), nullptr));
  return o;
}
Key newKey() {
  Pkey k(EVP_EC_gen("P-256"));
  must(bool(k));
  Key out{Bytes(32, 0), Bytes(65, 0)};
  size_t n;
  must(EVP_PKEY_get_octet_string_param(k.get(), OSSL_PKEY_PARAM_PUB_KEY,
                                       raw(out.pub), 65, &n));
  BIGNUM *d = nullptr;
  must(EVP_PKEY_get_bn_param(k.get(), OSSL_PKEY_PARAM_PRIV_KEY, &d));
  Number own(d);
  must(BN_bn2binpad(d, raw(out.secret), 32) == 32);
  return out;
}
/// Throws when the point is not on the curve.
static Pkey load(const Bytes &pub, const Bytes *secret = nullptr) {
  Own<OSSL_PARAM_BLD, OSSL_PARAM_BLD_free> b(OSSL_PARAM_BLD_new());
  OSSL_PARAM_BLD_push_utf8_string(b.get(), "group", "P-256", 0);
  OSSL_PARAM_BLD_push_octet_string(b.get(), "pub", pub.data(), pub.size());
  Number d(secret ? BN_bin2bn(raw(*secret), int(secret->size()), nullptr)
                  : nullptr);
  if (d)
    OSSL_PARAM_BLD_push_BN(b.get(), "priv", d.get());
  Own<OSSL_PARAM, OSSL_PARAM_free> p(OSSL_PARAM_BLD_to_param(b.get()));
  PkeyCtx c(EVP_PKEY_CTX_new_from_name(nullptr, "EC", nullptr));
  EVP_PKEY *k = nullptr;
  must(p && c && EVP_PKEY_fromdata_init(c.get()) > 0);
  must(EVP_PKEY_fromdata(c.get(), &k,
                         d ? EVP_PKEY_KEYPAIR : EVP_PKEY_PUBLIC_KEY,
                         p.get()) > 0);
  return Pkey(k);
}
Bytes ecdh(const Key &mine, const Bytes &theirPub) {
  Pkey a = load(mine.pub, &mine.secret), b = load(theirPub);
  PkeyCtx c(EVP_PKEY_CTX_new(a.get(), nullptr));
  Bytes o(32, 0);
  size_t n = 32;
  must(c && EVP_PKEY_derive_init(c.get()) > 0 &&
       EVP_PKEY_derive_set_peer(c.get(), b.get()) > 0);
  must(EVP_PKEY_derive(c.get(), raw(o), &n) > 0 && n == 32);
  return o;
}
bool signedBy(const Bytes &pub, const Bytes &data, const Bytes &sig) {
  if (pub.size() != 65 || sig.size() != 64)
    return false;
  Own<ECDSA_SIG, ECDSA_SIG_free> s(ECDSA_SIG_new());
  ECDSA_SIG_set0(s.get(), BN_bin2bn(raw(sig), 32, nullptr),
                 BN_bin2bn(raw(sig) + 32, 32, nullptr));
  unsigned char *der = nullptr;
  int n = i2d_ECDSA_SIG(s.get(), &der);
  if (n <= 0)
    return false;
  Bytes signature(reinterpret_cast<char *>(der), size_t(n));
  OPENSSL_free(der);
  Pkey k = load(pub);
  Own<EVP_MD_CTX, EVP_MD_CTX_free> c(EVP_MD_CTX_new());
  return EVP_DigestVerifyInit(c.get(), nullptr, EVP_sha256(), nullptr,
                              k.get()) == 1 &&
         EVP_DigestVerify(c.get(), raw(signature), signature.size(), raw(data),
                          data.size()) == 1;
}
static Bytes nonce(uint64_t n) {
  Bytes b(12, 0);
  for (int i = 12; i-- > 4; n >>= 8)
    b[i] = char(n);
  return b;
}
Bytes aesSeal(const Bytes &key, uint64_t n, const Bytes &plain) {
  CipherCtx c(EVP_CIPHER_CTX_new());
  Bytes iv = nonce(n), o(plain.size() + 16, 0);
  int w;
  must(EVP_EncryptInit_ex(c.get(), EVP_aes_256_gcm(), nullptr, raw(key),
                          raw(iv)));
  must(EVP_EncryptUpdate(c.get(), raw(o), &w, raw(plain), int(plain.size())));
  must(EVP_EncryptFinal_ex(c.get(), raw(o) + w, &w));
  must(EVP_CIPHER_CTX_ctrl(c.get(), EVP_CTRL_GCM_GET_TAG, 16,
                           raw(o) + plain.size()));
  return o;
}
Bytes aesOpen(const Bytes &key, uint64_t n, const Bytes &sealed) {
  if (sealed.size() <= 16)
    throw Bad("short");
  size_t len = sealed.size() - 16;
  CipherCtx c(EVP_CIPHER_CTX_new());
  Bytes iv = nonce(n), o(len, 0), tag = sealed.substr(len);
  int w;
  must(EVP_DecryptInit_ex(c.get(), EVP_aes_256_gcm(), nullptr, raw(key),
                          raw(iv)));
  must(EVP_DecryptUpdate(c.get(), raw(o), &w, raw(sealed), int(len)));
  must(EVP_CIPHER_CTX_ctrl(c.get(), EVP_CTRL_GCM_SET_TAG, 16, raw(tag)));
  if (EVP_DecryptFinal_ex(c.get(), raw(o) + w, &w) <= 0)
    throw Bad("seal");
  return o;
}
