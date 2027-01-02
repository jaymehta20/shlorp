// The history on the disk, so that it is still there after a restart. Every copy is one file that
// only this device can open, gone as soon as the copy leaves the list. The rules are the ones of
// mac/Sources/Core/Shelf.swift.
#include "app.h"
#include "pipe.h"
#include <algorithm>
#include <mutex>

static std::mutex door;  // the work comes from several threads
static std::set<Bytes> names;
static Bytes lastKey;
static int lastTurn = 0, lastQueueTurn = 0;
// Who still waits for which copy: ids only, sealed with the key of the history.
static const Bytes queueName = "waiting";

/// What cannot be opened any more is deleted.
static std::vector<Clip> readAll(const Bytes &key) {
  std::lock_guard lock(door);
  std::vector<Clip> clips;
  lastKey = key;
  for (auto &name : kept()) {
    if (name == queueName) continue;
    try {
      Clip c = Clip::unseal(readKept(name).value_or(""), key);
      if (hex(c.id) != name) throw Bad("another name");
      clips.push_back(c);
      names.insert(name);
    } catch (Bad &) {
      removeKept(name);
    }
  }
  return clips;
}
/// Makes the disk the same as this. The key is a new one after another device removed us.
static void writeAll(const std::vector<Clip> &clips, const Bytes &key, int turn) {
  std::lock_guard lock(door);
  if (turn < lastTurn) return;  // a newer one was faster
  lastTurn = turn;
  if (key != lastKey) names.clear();
  lastKey = key;
  std::set<Bytes> now;
  for (auto &c : clips)
    now.insert(hex(c.id));
  std::erase_if(names, [&](auto &name) {
    if (now.count(name)) return false;
    removeKept(name);
    return true;
  });
  for (auto &c : clips)
    if (Bytes name = hex(c.id); !names.count(name) && writeKept(name, c.seal(key)))
      names.insert(name);  // a full disk: the next time
}
/// Nothing when there is none, or it is damaged.
static std::map<Bytes, std::vector<Bytes>> readQueue(const Bytes &key) {
  std::lock_guard lock(door);
  std::map<Bytes, std::vector<Bytes>> queue;
  try {
    Bytes sealed = readKept(queueName).value_or("");
    Reader s{sealed};
    Bytes n = s.take(8), plain = aesOpen(key, num(n), s.rest());
    Reader r{plain};
    while (!r.done()) {
      auto &ids = queue[r.take(16)];
      for (auto count = num(r.take(4)); count; count--)
        ids.push_back(r.take(16));
    }
  } catch (Bad &) {
    queue.clear();
  }
  return queue;
}
static void writeQueue(const Bytes &plain, const Bytes &key, int turn) {
  std::lock_guard lock(door);
  if (turn < lastQueueTurn) return;
  lastQueueTurn = turn;
  if (plain.empty()) return removeKept(queueName);
  Bytes n = randomBytes(8);
  writeKept(queueName, n + aesSeal(key, num(n), plain));
}
void App::keepQueue(bool now) {
  if (!isRead) return;
  Bytes plain;
  for (auto &[device, line] : link.queued()) {
    Bytes ids;
    for (auto &c : line)
      if (!brief.count(c.id) && std::any_of(history.clips.begin(), history.clips.end(),
                                            [&](auto &k) { return k.id == c.id && !k.big; }))
        ids += c.id;
    if (!ids.empty()) plain += device + be(ids.size() / 16, 4) + ids;
  }
  Bytes key = link.circle.historyKey();
  static std::optional<Bytes> last;
  static int turn = 0;
  if (!now && last == key + plain) return;
  last = key + plain;
  auto work = [plain, key, turn = ++turn]() -> Do {
    writeQueue(plain, key, turn);
    return {};
  };
  now ? void(work()) : background(work);
}

void App::readHistory() {
  background([this, key = link.circle.historyKey()]() -> Do {
    auto old = readAll(key);  // first: it says which key the folder is for
    return [this, old, queue = readQueue(key)] {
      std::vector<Clip> added;
      for (auto &c : old)  // something copied since then is newer
        if (std::none_of(history.clips.begin(), history.clips.end(),
                         [&](auto &o) { return o.id == c.id || o.same(c); })) {
          history.add(c);
          added.push_back(c);
        }
      isRead = true;
      for (auto &[device, ids] : queue) {
        if (!link.circle.find(device)) continue;
        std::vector<Bytes> to{device};
        for (auto &id : ids)
          for (auto &c : history.clips)
            if (c.id == id && !c.big && c.date > wallMs() - 86'400'000) {
              link.send(c, &to);
              break;
            }
      }
      refresh();
      if (selected.empty() && !rows.empty()) selected = rows[0].id;
      tidyUp();
      makeThumbs(added);
    };
  });
}
/// now: quitting, and what was copied last has to be there too.
void App::keepHistory(bool now) {
  if (!isRead) return;  // it would delete what was not read yet
  static int turn = 0;
  auto work = [clips = history.clips, key = link.circle.historyKey(), brief = brief,
               turn = ++turn]() mutable -> Do {
    std::erase_if(clips, [&](auto &c) { return c.big || brief.count(c.id); });
    writeAll(clips, key, turn);
    return {};
  };
  now ? void(work()) : background(work);
  if (now) keepQueue(true);
}
