// What "is there a newer version" looks like. The same file for all apps, made and signed by
// ../release/release.py: line 1: signature (P-256 over everything after it, in hex). Then one line
// per platform: platform build version size sha256 url
#pragma once
#include "core.h"
#define SHLORP_UPDATES "https://getshlorp.vercel.app/latest.txt"
// clang-format off: release.py looks for the key in one piece
#define SHLORP_KEY "043c0f5004693a25088f72762607cdac117379b35826aa1a74961f5eea8fa47e0c59d3c82891f9f62836a3addc89bbbc6f38669773201bae5b6ba8388ec85285e3"
// clang-format on
struct Update {
  int build = 0;
  size_t size = 0;
  Bytes version, sum, url;
};
inline std::optional<Update> newer(const Bytes &file, const Bytes &key, const Bytes &platform,
                                   int build) {
  size_t end = file.find('\n');
  if (end == Bytes::npos || !signedBy(key, file.substr(end + 1), unhex(file.substr(0, end))))
    return {};
  for (size_t at = end + 1, next; at < file.size(); at = next + 1) {
    next = std::min(file.find('\n', at), file.size());
    std::vector<Bytes> w(1);
    for (char c : file.substr(at, next - at))
      if (c == ' ')
        w.push_back("");
      else
        w.back() += c;
    if (w.size() != 6 || w[0] != platform || atoi(w[1].c_str()) <= build ||
        !w[5].starts_with("https://"))
      continue;
    return Update{atoi(w[1].c_str()), size_t(atoll(w[3].c_str())), w[2], w[4], w[5]};
  }
  return {};
}
