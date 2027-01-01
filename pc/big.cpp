#include "big.h"
#include "pipe.h"

static const Bytes prefix = ".shlorp-";

static Bytes small(Bytes s) {  // shortcut: only a to z, other letters when two files clash on that
  for (char &c : s)
    c = char(tolower(uint8_t(c)));
  return s;
}
/// Linux takes any bytes as a name, the others only text.
static Bytes asText(Bytes s) {
  if (!isText(s))
    for (char &c : s)
      if (uint8_t(c) > 127) c = '_';
  return s;
}

// ---- what there is
void Tree::add(Entry e) {
  // the number of a piece has 4 bytes
  if (e.size > INT64_MAX || (size + e.size) / piece >= UINT32_MAX) throw Bad("too big");
  if (entries.size() >= most) throw Bad("too many");
  starts.push_back(size);
  size += e.size;
  entries.push_back(std::move(e));
}
/// Links are left out: they could lead out of the folder.
void Tree::look(const Bytes &path, const Bytes &name, int deep) {
  auto info = infoOf(path);
  if (!info || deep > 190) return;
  if (!info->isFolder) return add({asText(name), info->size, info->changed, path});
  add({asText(name) + "/", 0, info->changed, path});
  auto all = namesIn(path);
  std::sort(all.begin(), all.end());  // the same again after the line was lost
  for (auto &next : all)
    if (next != ".DS_Store") look(path + "/" + next, name + "/" + next, deep + 1);
}
Tree::Tree(const std::vector<Bytes> &paths) {
  for (auto &path : paths)
    if (Bytes name = path.substr(path.rfind('/') + 1); !name.empty()) look(path, name, 0);
}
std::optional<Big> Big::of(const std::vector<Bytes> &paths) try {
  Tree t(paths);
  if (t.entries.empty()) return {};
  Bytes first = t.entries[0].path;
  return Big{first.substr(0, first.find('/')), t.size,
             uint16_t(std::min<size_t>(paths.size(), 65535)), t.entries[0].isFolder(), paths};
} catch (Bad &) {
  return {};
}

Bytes Tree::wire() const {
  Bytes out;
  out.reserve(entries.size() * 64);
  for (auto &e : entries) {
    if (e.path.size() > 65535) throw Bad("path");
    out += be(e.path.size(), 2) + e.path + be(e.size, 8) + be(uint64_t(e.changed), 8);
  }
  return out;
}
/// None leads out of the folder, and no two are the same, whatever the capitals.
Tree Tree::parse(const Bytes &wire) {
  Tree t;
  Reader r{wire};
  std::map<Bytes, Bytes> folders;
  std::set<Bytes> taken;
  auto own = [&](const Bytes &path, const Bytes &name) {
    size_t dot = std::min(name.size(), name.rfind('.'));
    Bytes all = path + name;
    for (int turn = 2; !taken.insert(small(all)).second; turn++)
      all = path + name.substr(0, dot) + " " + std::to_string(turn) + name.substr(dot);
    return all;
  };
  while (!r.done()) {
    Bytes raw = r.take(num(r.take(2)));
    uint64_t size = num(r.take(8));
    auto changed = int64_t(num(r.take(8)));
    if (!isText(raw)) throw Bad("path");
    std::vector<Bytes> names;
    for (size_t at = 0, end; at < raw.size(); at = end + 1) {
      end = std::min(raw.size(), raw.find('/', at));
      if (end > at) names.push_back(allowed(fileName(raw.substr(at, end - at))));
    }
    bool isFolder = raw.ends_with('/');
    if (names.empty() || names.size() > 200 || (isFolder && size)) throw Bad("path");
    Bytes file = isFolder ? "" : names.back(), at, key;
    if (!isFolder) names.pop_back();
    for (auto &name : names) {
      key += small(name) + "/";
      auto known = folders.find(key);
      at = known != folders.end() ? known->second : folders[key] = own(at, name) + "/";
    }
    t.add({isFolder ? at : own(at, file), size, changed});
  }
  if (t.entries.empty()) throw Bad("nothing");
  return t;
}
std::vector<Tree::Part> Tree::parts(uint64_t n) const {
  uint64_t begin = n * piece, end = begin + length(n);
  std::vector<Part> out;
  auto first = size_t(std::upper_bound(starts.begin(), starts.end(), begin) - starts.begin()) - 1;
  for (size_t i = first; i < entries.size() && starts[i] < end; i++) {
    uint64_t from = std::max(begin, starts[i]), to = std::min(end, starts[i] + entries[i].size);
    if (to > from) out.push_back({i, from - starts[i], size_t(from - begin), size_t(to - from)});
  }
  return out;
}

// ---- from the disk
Source::Source(Tree t, uint64_t from)
    : tree(std::move(t)),
      next(std::min(from, tree.pieces())),
      gone(std::min(tree.size, next * Tree::piece)) {}
std::optional<uint64_t> Source::take() {
  std::lock_guard lock(door);
  if (next >= tree.pieces()) return {};
  return next++;
}
void Source::left(uint64_t piece) {
  std::lock_guard lock(door);
  gone += tree.length(piece);
}
uint64_t Source::sent() {
  std::lock_guard lock(door);
  return gone;
}
void Source::stop() {
  std::lock_guard lock(door);
  next = tree.pieces();
}
Bytes Source::read(uint64_t piece) {
  Bytes out(tree.length(piece), 0);
  for (auto &p : tree.parts(piece)) {
    auto &e = tree.entries[p.entry];
    std::shared_ptr<DiskFile> file;
    bool isLast = p.at + p.count == e.size;
    {
      std::lock_guard lock(door);
      if (auto i = open.find(p.entry); i != open.end()) {
        file = i->second;
        if (isLast) open.erase(i);
      }
    }
    if (!file) {
      file = std::make_shared<DiskFile>(e.from, false);
      std::lock_guard lock(door);
      if (!isLast) open[p.entry] = file;
    }
    file->read(p.at, out.data() + p.from, p.count);
    // after reading: somebody can be saving it right now
    Info now = file->info();
    if (now.size != e.size || now.changed != e.changed) throw Bad("changed");
  }
  return out;
}

// ---- to the disk
/// Unfinished things sit next to where they will be, in a folder that is not shown.
Sink::Sink(Tree t, Bytes list_, Bytes folder_)
    : tree(std::move(t)),
      list(std::move(list_)),
      folder(std::move(folder_)),
      hidden(folder + "/" + prefix + hex(randomBytes(8))),
      have(tree.pieces()) {
  try {
    makeFolder(hidden);
    std::set<Bytes> made;
    for (auto &e : tree.entries) {
      size_t end = e.path.rfind('/');
      if (end != Bytes::npos && made.insert(e.path.substr(0, end)).second)
        makeFolder(hidden + "/" + e.path.substr(0, end));
      if (!e.size && !e.isFolder()) DiskFile(hidden + "/" + e.path, true).finish(e.changed);
    }
  } catch (Bad &) {
    removeAll(hidden);
    throw;
  }
}
Sink::~Sink() {
  open.clear();
  if (!finished) removeAll(hidden);
}
void Sink::tidy(const Bytes &folder) {
  for (auto &name : namesIn(folder))
    if (name.starts_with(prefix)) removeAll(folder + "/" + name);
}
uint64_t Sink::received() {
  std::lock_guard lock(door);
  return got;
}
uint64_t Sink::firstMissing() {
  std::lock_guard lock(door);
  return uint64_t(std::find(have.begin(), have.end(), false) - have.begin());
}
void Sink::write(uint64_t piece, const Bytes &data) {
  {
    std::lock_guard lock(door);
    if (have[piece]) return;
    have[piece] = true;
  }
  try {
    for (auto &p : tree.parts(piece)) {
      auto &e = tree.entries[p.entry];
      Bytes path = hidden + "/" + e.path;
      std::shared_ptr<DiskFile> file;
      bool isWhole = p.count == e.size;
      if (isWhole)
        file = std::make_shared<DiskFile>(path, true);
      else {
        std::lock_guard lock(door);
        auto &kept = open[p.entry];
        if (!kept) kept = std::make_shared<DiskFile>(path, true);
        file = kept;
      }
      file->write(p.at, data.data() + p.from, p.count);
      if (!isWhole) {
        std::lock_guard lock(door);
        auto &rest = missing.try_emplace(p.entry, e.size).first->second;
        if (rest -= p.count) continue;
        missing.erase(p.entry);
        open.erase(p.entry);
      }
      file->finish(e.changed);
    }
  } catch (Bad &) {
    std::lock_guard lock(door);
    have[piece] = false;
    throw;
  }
  std::lock_guard lock(door);
  got += data.size();
}
std::vector<Bytes> Sink::finish() {
  std::vector<Bytes> out;
  std::set<Bytes> tops;
  for (auto &e : tree.entries) {
    Bytes top = e.path.substr(0, e.path.find('/'));
    if (!tops.insert(top).second) continue;
    size_t dot = std::min(top.size(), top.rfind('.'));
    if (!dot) dot = top.size();  // .env
    Bytes to = folder + "/" + top;
    for (int turn = 2; !moveTo(hidden + "/" + top, to); turn++)
      to = folder + "/" + top.substr(0, dot) + " " + std::to_string(turn) + top.substr(dot);
    out.push_back(to);
  }
  finished = true;
  removeAll(hidden);
  return out;
}
