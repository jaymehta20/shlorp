// The door that only test builds have: a line comes in on stdin, and one with
// the state goes out. For the apps that are built on pc/core.h; the pretend
// clipboard is `board`.
#pragma once
#include "core.h"
#include <cstdio>
#include <fstream>
#include <sstream>
#include <unistd.h>

struct Door {
  Link &link;
  History &history;
  Bytes board = "-", typed;
  std::map<Bytes, Found> near;

  Door(Link &link, History &history) : link(link), history(history) {
    setvbuf(stdout, nullptr, _IOLBF, 0);
    link.arrived = [this](const Clip &c) {
      this->history.add(c);
      if (this->history.clips[0].id == c.id && !c.late) put(c);
    };
  }

  virtual ~Door() = default;

  /// False when the test has left.
  bool read() {
    char b[4096];
    auto got = ::read(0, b, sizeof b);
    if (got <= 0) return false;
    typed.append(b, size_t(got));
    for (size_t at; (at = typed.find('\n')) != Bytes::npos;) {
      Bytes line = typed.substr(0, at);
      typed.erase(0, at + 1);
      obey(line);
    }
    return true;
  }

 protected:
  void put(const Clip &c) {
    Bytes sum = hex(sha256(c.text())).substr(0, 12);
    board = c.image ? "image " + sum : c.look == Look::file ? c.title + " " + sum : c.text();
  }
  virtual void copy(const Clip &c) {
    history.add(c);
    link.send(c);
    put(c);
  }
  virtual void copyFiles(const Bytes &list) {  // one, or several: a|b
    std::vector<File> all;
    std::stringstream paths(list);
    for (Bytes path; std::getline(paths, path, '|');)
      all.push_back(open(path));
    copy(all.size() > 1 ? Clip::several(Clip::pack(all))
                        : Clip(false, all[0].data, "", "", 0, all[0].name));
  }
  virtual void other(const Bytes &, const Bytes &) {}  // more words
  virtual Bytes more() { return ""; }                  // and more to say

 private:
  static File open(const Bytes &path) {
    std::ifstream f(path);
    std::stringstream s;
    s << f.rdbuf();
    return {path.substr(path.rfind('/') + 1), s.str()};
  }
  /// meet <id> <host> <port> <kind> <name>
  void meet(const Bytes &words) {
    std::stringstream s(words);
    Bytes id, host, name;
    int port, kind;
    s >> id >> host >> port >> kind;
    std::getline(s >> std::ws, name);
    id = unhex(id);
    std::erase_if(near, [&](auto &f) { return f.second.name == name; });  // it has a new id
    std::vector<Bytes> hosts;  // several with commas between
    std::stringstream list(host);
    for (Bytes one; std::getline(list, one, ',');)
      hosts.push_back(one);
    near[id] = {id, name, Kind(kind), hosts, uint16_t(port)};
    link.around(near);
  }
  void obey(const Bytes &line) {
    size_t sp = line.find(' ');
    Bytes word = line.substr(0, sp), rest = sp == Bytes::npos ? "" : line.substr(sp + 1);
    auto named = [&](auto act) {
      for (auto &d : std::vector(link.circle.devices))
        if (d.name == rest) act(d);
    };
    if (word == "meet") meet(rest);
    if (word == "pair") link.startPairing();
    if (word == "tap")
      for (auto &f : link.found())
        if (f.name == rest) link.pair(f.id);
    if (word == "yes") link.confirm();
    if (word == "close") link.stopPairing();
    if (word == "copy") copy(Clip(false, rest));
    if (word == "copyimage") copy(Clip(true, open(rest).data));
    if (word == "copyfile") copyFiles(rest);
    if (word == "sendto")
      named([&](auto &d) {
        std::vector<Bytes> to{d.id};
        link.send(history.clips[0], &to);
      });
    if (word == "mute") named([&](auto &d) { link.mute(d.id, !d.muted); });
    if (word == "remove") named([&](auto &d) { link.forget(d.id); });
    if (word == "check") link.check();
    other(word, rest);
    answer(word);
  }
  void answer(const Bytes &word) {
    printf("%s | port %d | id %s | pairing %d %s%s | found [", word.c_str(), link.circle.port,
           hex(link.circle.id).c_str(), link.pairing,
           link.pairing == Link::comparing ? link.code.c_str() : "",
           link.agreed       ? " agreed"
           : link.unanswered ? " unanswered"
                             : "");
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
    printf("]%s | waiting %d | board %s\n", more().c_str(), waiting, board.c_str());
  }
};
