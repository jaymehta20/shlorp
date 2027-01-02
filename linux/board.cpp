// What to take from the clipboard, and what to put there.
#include "app.h"
#include "linux.h"
#include <algorithm>
#include <cerrno>
#include <fcntl.h>
#include <gdk/gdkwayland.h>
#include <sys/stat.h>
#include <thread>
#include <unistd.h>
#include <utility>

static const char *const fromUs = "application/x-shlorp", *const uris = "text/uri-list",
                         *const gnomeFiles = "x-special/gnome-copied-files",
                         *const kdeCut = "application/x-kde-cutselection",
                         *const kdeSecret = "x-kde-passwordManagerHint";
static const Types texts{"text/plain;charset=utf-8", "UTF8_STRING", "text/plain"},
    images{"image/png", "image/jpeg"};

static bool in(const Types &all, const Bytes &one) {
  return std::find(all.begin(), all.end(), one) != all.end();
}
static const Bytes *firstOf(const Types &wanted, const Types &offered) {
  for (auto &w : wanted)
    if (in(offered, w)) return &w;
  return nullptr;
}

void Board::start() {
  if (GDK_IS_WAYLAND_DISPLAY(gdk_display_get_default()))
    clipboard = wayland(*this);
  else
    clipboard = x11(*this);
}

// ---- somebody copied
void Board::offered(const Types &types) {
  int mine = ++turn;
  if (in(types, fromUs)) return;
  ours = false;
  tooBig("");
  if (in(types, kdeSecret)) return;  // password managers mark what nobody else should keep
  auto fetch = [this, mine](const Bytes &type, std::function<void(Bytes)> act) {
    Bytes what = type.starts_with("image/") ? "Photo" : "Text";
    clipboard->fetch(type, [this, mine, what, act = std::move(act)](Bytes b) {
      if (mine != turn) return;  // something newer was copied
      if (b.size() > maxClip) return tooBig(what);
      if (!b.empty()) act(std::move(b));
    });
  };
  auto files = [this](Bytes b) { gotFiles(b); };
  if (in(types, uris)) {  // what was cut stays here: it is about to move
    if (in(types, gnomeFiles))
      return fetch(gnomeFiles, [files](Bytes b) {
        if (!b.starts_with("cut")) files(b.substr(std::min(b.size(), b.find('\n') + 1)));
      });
    if (in(types, kdeCut))
      return clipboard->fetch(kdeCut, [this, mine, files](Bytes cut) {
        if (mine != turn || cut.starts_with("1")) return;
        clipboard->fetch(uris, [this, mine, files](Bytes b) {
          if (mine == turn) files(b);
        });
      });
    return fetch(uris, files);
  }
  if (auto type = firstOf(texts, types))
    return fetch(*type, [this](Bytes b) {
      while (!b.empty() && !b.back())
        b.pop_back();
      if (!g_utf8_validate(b.data(), gssize(b.size()), nullptr)) return;
      Bytes out;
      out.reserve(b.size());
      for (size_t i = 0; i < b.size(); i++)
        if (b[i] != '\r' || i + 1 == b.size() || b[i + 1] != '\n')
          out += b[i];  // everyone else ends lines with one character
      if (!out.empty()) copied(Clip(false, clean(out)));
    });
  if (auto type = firstOf(images, types))
    fetch(*type, [this](Bytes b) { copied(Clip(true, std::move(b))); });
}
/// Up to 64 MB is kept in the history. What is bigger, and a folder, only as long as it is there.
void Board::gotFiles(const Bytes &list) {
  char **uri = g_uri_list_extract_uris(list.c_str());
  Paths all;
  bool good = true;
  for (char **u = uri; *u && good; u++) {
    char *path = g_filename_from_uri(*u, nullptr, nullptr);
    good = path;
    if (good) all.push_back(path);
    g_free(path);
  }
  g_strfreev(uri);
  if (!good || all.empty()) return;
  auto nameOf = [](const Bytes &path) {
    char *text =
        g_utf8_make_valid(path.c_str() + path.rfind('/') + 1, -1);  // Linux takes any bytes
    Bytes name = text;
    g_free(text);
    return name;
  };
  // the disk can be slow, and what is copied next does not drop this: it is sorted by its date
  background([this, all, nameOf, date = wallMs(), mine = turn]() -> Do {
    uint64_t size = 0;
    bool isBig = all.size() > maxFiles;
    for (auto &path : all) {
      struct stat s;
      if (stat(path.c_str(), &s) || !(S_ISREG(s.st_mode) || S_ISDIR(s.st_mode))) return {};
      isBig |= S_ISDIR(s.st_mode);
      size += uint64_t(s.st_size);
    }
    if (all.size() > 1)
      for (auto &path : all)
        size += nameOf(path).size() + 5;
    if (isBig || size > maxClip) return offer(all, date, mine);
    std::vector<File> files;
    size_t bytes = 0;
    for (auto &path : all) {
      auto b = readFile(path);
      if (!b) return {};
      bytes += b->size();
      files.push_back({nameOf(path), std::move(*b)});
    }
    if (!bytes) return {};
    Big source{fileName(files[0].name), bytes, uint16_t(files.size()), false, all};
    auto got = [this, source](Clip c) -> Do {
      c.source = source;
      return [this, c] { copied(c); };
    };
    if (files.size() > 1) return got(Clip::several(Clip::pack(files), "", "", date));
    Bytes ext = all[0].substr(std::min(all[0].size(), all[0].rfind('.')));
    bool picture = false;
    for (auto e : {".png", ".jpg", ".jpeg", ".heic", ".webp"})
      picture |= !g_ascii_strcasecmp(ext.c_str(), e);
    return got(Clip(picture, std::move(files[0].data), "", "", date, picture ? "" : files[0].name));
  });
}

Do Board::offer(const Paths &all, int64_t date, int mine) {
  Bytes home = Bytes(g_get_home_dir()) + "/";
  for (auto &path : all)  // nobody means everything there is
    if (home.starts_with(path == "/" ? path : path + "/")) return {};
  return [this, mine, date, all, big = Big::of(all)] {
    if (big) return copied(Clip::offer(*big, "", "", date));
    if (mine != turn) return;
    tooBig(all.size() > 1 ? std::to_string(all.size()) + " files"
                          : all[0].substr(all[0].rfind('/') + 1));
  };
}

// ---- somebody pastes
void Board::put(const Clip &c, std::function<void(bool)> there) {
  if (!clipboard) return there(false);
  held = c;
  ours = true;
  tooBig("");
  turn++;
  Types types{fromUs};
  if (c.image) {
    if (c.body->size > 2 && !memcmp(c.body->data, "\xFF\xD8", 2)) types.push_back("image/jpeg");
    types.push_back("image/png");
  } else if (c.look != Look::file) {
    types.insert(types.end(), texts.begin(), texts.end());
    if (c.look == Look::secret) types.push_back(kdeSecret);  // the history of KDE leaves it alone
  } else
    types.insert(types.end(), {uris, gnomeFiles});
  png = {};
  if (c.image && !c.text().starts_with("\x89PNG")) {
    std::packaged_task<Bytes()> make([c] { return encodePng(c.text()); });
    png = make.get_future().share();
    std::thread(std::move(make)).detach();
  }
  there(clipboard->offer(types));
}
/// Making it can take a moment, so it may run on another thread.
Do Board::paste(const Bytes &type, std::function<void(const Bytes &)> give) {
  Clip c = held;
  if (!c.body || type == fromUs) return [give] { give(""); };
  if (type == kdeSecret) return [give] { give("secret"); };
  if (type == uris || type == gnomeFiles) {
    Bytes list = type == uris ? "" : "copy";
    for (auto &path : place(c)) {
      char *uri = g_filename_to_uri(path.c_str(), nullptr, nullptr);
      list += type == uris ? Bytes(uri) + "\r\n" : "\n" + Bytes(uri);
      g_free(uri);
    }
    return [give, list] { give(list); };
  }
  return [give, c, type, png = png] {
    give(type == "image/png" && png.valid() ? png.get() : c.text());
  };
}

// ---- a file can only be pasted from a place, under its own name
static Bytes filesFolder() {
  return placeFor("XDG_CACHE_HOME", ".cache");
}
Board::Paths Board::place(const Clip &c) {
  auto isThere = [](const Bytes &path) { return !access(path.c_str(), F_OK); };
  if (c.big) return c.big->paths;
  if (c.source) {  // copied here and not changed since: no need to write it all again
    auto parts = c.files();
    auto &from = c.source->paths;
    bool same = from.size() == parts.size();
    for (size_t i = 0; same && i < from.size(); i++) {
      struct stat s;
      same = !stat(from[i].c_str(), &s) && uint64_t(s.st_size) == parts[i].size &&
             int64_t(s.st_mtim.tv_sec) * 1000 + s.st_mtim.tv_nsec / 1'000'000 <= c.date;
    }
    if (same) return from;
  }
  if (auto i = files.find(c.id);
      i != files.end() && std::all_of(i->second.begin(), i->second.end(), isThere))
    return i->second;
  Bytes own = filesFolder() + "/" + hex(c.id.substr(0, 4));
  makeFolders(own);
  Paths all;
  for (auto &file : c.files()) {
    Bytes path = own + "/" + file.name;
    int f = open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC | O_NOFOLLOW, 0600);
    bool ok = f >= 0 && writeAll(f, c.inside(file));
    if (f < 0 || close(f) || !ok) {
      if (errno == ENOSPC || errno == EDQUOT)
        post([title = c.title, id = c.id] { app->tell(title, "Not enough room", id); });
      wipe(own);
      return {};
    }
    all.push_back(path);
  }
  return files[c.id] = all;
}
/// Only files that can still be pasted keep their place.
void Board::tidy(const std::vector<Clip> &kept) {
  static bool first = true;
  if (std::exchange(first, false))  // what the last run left could still be pasted for a day
    each(filesFolder(), [](const Bytes &name) {
      Bytes own = filesFolder() + "/" + name;
      struct stat s;
      if (!stat(own.c_str(), &s) && S_ISDIR(s.st_mode) && wallMs() / 1000 - s.st_mtime > 86400)
        wipe(own);
    });
  std::erase_if(files, [&](auto &f) {
    if (ours && f.first == held.id) return false;
    for (auto &c : kept)
      if (c.id == f.first) return false;
    wipe(f.second[0].substr(0, f.second[0].rfind('/')));
    return true;
  });
}
