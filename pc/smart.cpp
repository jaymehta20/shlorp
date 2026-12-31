// What Shlorp notices about a text. The rules are the ones of mac/Sources/Core/Smart.swift, and
// test/copies.txt has examples for all of them.
#include "core.h"
#include <algorithm>
#include <cstring>

static bool digit(char c) {
  return c >= '0' && c <= '9';
}
static bool capital(char c) {
  return c >= 'A' && c <= 'Z';
}
static bool plain(char c) {
  return digit(c) || capital(c) || (c >= 'a' && c <= 'z');
}
static bool inKey(char c) {
  return plain(c) || c == '_' || c == '-';
}
static Bytes lower(Bytes s) {
  for (char &c : s)
    if (capital(c)) c = char(c + 32);
  return s;
}
static Bytes trimmed(const Bytes &s) {
  size_t a = s.find_first_not_of(" \t\r\n"), z = s.find_last_not_of(" \t\r\n");
  return a == Bytes::npos ? "" : s.substr(a, z - a + 1);
}
static bool hasSpace(const Bytes &s) {
  return s.find_first_of(" \t\r\n\v\f") != Bytes::npos;
}
static Bytes dots(const Bytes &s) {
  return "•••• " + s.substr(s.size() - 4);
}

/// Sixteen letters and numbers in a row, with a number in it: not just words with dashes.
static bool looksRandom(const Bytes &s) {
  size_t row = 0, sinceDigit = 16;
  for (char c : s) {
    row = plain(c) ? row + 1 : 0;
    sinceDigit = digit(c) ? 0 : sinceDigit + 1;
    if (row >= 16 && sinceDigit < 16) return true;
  }
  return false;
}
/// One word of a text: is it a key that a big service hands out? `rest` begins with the word.
static bool isKey(const Bytes &word, const char *rest, size_t left) {
  for (auto start : {"sk-", "sk_live_", "rk_live_", "gho_", "ghp_", "ghs_", "ghu_", "github_pat_",
                     "glpat-", "xoxa-", "xoxb-", "xoxp-", "xoxr-", "xoxs-", "npm_", "hf_"})
    if (word.starts_with(start) && looksRandom(word.substr(strlen(start)))) return true;
  if ((word.starts_with("AKIA") || word.starts_with("ASIA")) && word.size() >= 20 &&
      std::all_of(word.begin(), word.begin() + 20, [](char c) { return digit(c) || capital(c); }) &&
      (word.size() == 20 || !plain(word[20])))
    return true;
  if (word.starts_with("AIza") && word.size() >= 39) return true;
  if (!word.starts_with("eyJ") || word.size() < 11) return false;
  size_t dot = word.size(), end = dot + 1;  // a token for the web: three words with dots
  while (end < left && inKey(rest[end]))
    end++;
  return end - dot > 11 && !strncmp(rest + dot, ".eyJ", 4) && end + 1 < left && rest[end] == '.' &&
         inKey(rest[end + 1]);
}
static Bytes hiddenCard(const Bytes &text) {
  if (text.size() > 40) return "";
  Bytes card = trimmed(text), all;
  for (size_t i = 0; i < card.size(); i++) {
    if (digit(card[i]))
      all += card[i];
    else if ((card[i] != ' ' && card[i] != '-') || !i || !digit(card[i - 1]))
      return "";
  }
  if (all.size() < 15 || !digit(card.back())) return "";
  int two = std::stoi(all.substr(0, 2));
  bool sixteen = all[0] == '4' || all[0] == '6' || (two >= 51 && two <= 55) ||
                 (two >= 22 && two <= 27) || two == 81 || two == 82 || all.starts_with("508");
  if (all.size() != (sixteen ? 16 : two == 34 || two == 37 ? 15 : 0)) return "";
  int sum = 0;
  for (size_t i = 0; i < all.size(); i++) {  // every card number has this sum
    int n = (all[all.size() - 1 - i] - '0') * (i % 2 ? 2 : 1);
    sum += n / 10 + n % 10;
  }
  return sum % 10 ? "" : dots(all);
}
Bytes hidden(const Bytes &text) {
  Bytes start = text.substr(0, 16384);  // more than that is a document
  for (size_t i = 0; (i = start.find("-----BEGIN ", i)) != Bytes::npos; i += 11) {
    size_t end = i + 11;
    while (end < start.size() && (capital(start[end]) || start[end] == ' '))
      end++;
    if (start.substr(i + 10, end - i - 10).ends_with(" PRIVATE KEY") &&
        !start.compare(end, 5, "-----"))
      return "Private key";
  }
  for (size_t i = 0; i < start.size(); i++) {
    if (!inKey(start[i])) continue;
    size_t end = i;
    while (end < start.size() && inKey(start[end]))
      end++;
    Bytes word = start.substr(i, end - i);
    if (isKey(word, start.data() + i, start.size() - i)) {
      if (word.starts_with("eyJ"))  // the end of its third word
        for (int dot = 0;
             end < start.size() && (inKey(start[end]) || (start[end] == '.' && dot < 2)); end++)
          dot += start[end] == '.';
      return dots(start.substr(i, end - i));
    }
    i = end;
  }
  return hiddenCard(text);
}

/// Where the name of the server begins and ends, or nothing when this is not one link.
static std::pair<size_t, size_t> hostOf(const Bytes &link) {
  size_t from = link.starts_with("https://") ? 8 : link.starts_with("http://") ? 7 : 0;
  if (!from || hasSpace(link)) return {};
  return {from, std::min(link.size(), link.find_first_of("/?#", from))};
}
Bytes clean(const Bytes &text) {
  if (text.size() > 8192) return text;
  Bytes link = trimmed(text);
  auto [from, to] = hostOf(link);
  size_t ask = link.find('?');
  if (from == to || ask == Bytes::npos) return text;
  Bytes host = "." + lower(link.substr(from, to - from));
  bool shares = false;
  for (auto s : {".youtube.com", ".youtu.be", ".spotify.com"})
    shares |= host.ends_with(s);
  size_t end = std::min(link.size(), link.find('#', ask));
  Bytes kept;
  bool changed = false;
  for (size_t at = ask + 1; at <= end;) {
    size_t next = std::min(end, link.find('&', at));
    Bytes part = link.substr(at, next - at), name = lower(part.substr(0, part.find('=')));
    bool follows = name.starts_with("utm_") || (shares && name == "si");
    for (auto n : {"fbclid", "gclid", "gbraid", "wbraid", "msclkid", "twclid", "ttclid", "yclid",
                   "igsh", "igshid", "mc_cid", "mc_eid", "_ga", "ref_src"})
      follows |= name == n;
    changed |= follows;
    if (!follows) kept += (kept.empty() ? "?" : "&") + part;
    at = next + 1;
  }
  return changed ? link.substr(0, ask) + kept + link.substr(end) : text;
}

Bytes Clip::opens() const {
  if (image || !name.empty() || body->size > 8192) return "";
  Bytes t = trimmed(text());
  if (hasSpace(t)) return "";
  if (look == Look::link) return hostOf(t).first ? t : "https://" + t;
  size_t at = t.find('@');
  if (!at || at == Bytes::npos) return "";
  Bytes who = t.substr(0, at), host = t.substr(at + 1);
  size_t dot = host.rfind('.');
  bool ok =
      dot != Bytes::npos && dot && host.size() - dot > 2 && host[0] != '.' &&
      host.find("..") == Bytes::npos &&
      std::all_of(host.begin(), host.end(),
                  [](char c) { return plain(c) || c == '-' || c == '.'; }) &&
      std::none_of(host.begin() + long(dot), host.end(),
                   [](char c) { return digit(c) || c == '-'; }) &&
      std::all_of(who.begin(), who.end(), [](char c) { return inKey(c) || c == '.' || c == '+'; });
  return ok ? "mailto:" + t : "";
}
bool Clip::isCode() const {
  if (image || !name.empty() || body->size < 4 || body->size > 8) return false;
  return std::all_of(body->data, body->data + body->size, [](char c) { return digit(c); });
}
