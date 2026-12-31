// What to take from the clipboard, and what to put there.
#include "linux.h"
#include <algorithm>
#include <dirent.h>
#include <fcntl.h>
#include <gdk/gdkwayland.h>
#include <sys/stat.h>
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
      if (!out.empty()) copied(false, std::move(out), "");
    });
  if (auto type = firstOf(images, types))
    fetch(*type, [this](Bytes b) { copied(true, std::move(b), ""); });
}
/// One file: folders and several at once stay here.
void Board::gotFiles(const Bytes &list) {
  char **all = g_uri_list_extract_uris(list.c_str());
  char *path = all[0] && !all[1] ? g_filename_from_uri(all[0], nullptr, nullptr) : nullptr;
  g_strfreev(all);
  if (!path) return;
  Bytes p = path;
  g_free(path);
  struct stat s;
  if (stat(p.c_str(), &s) || !S_ISREG(s.st_mode)) return;
  if (uint64_t(s.st_size) > maxClip) return tooBig(p.substr(p.rfind('/') + 1));
  Bytes ext = p.substr(std::min(p.size(), p.rfind('.')));
  bool picture = false;
  for (auto e : {".png", ".jpg", ".jpeg", ".heic", ".webp"})
    picture |= !g_ascii_strcasecmp(ext.c_str(), e);
  background([this, p, picture, mine = turn]() -> Do {
    auto b = readFile(p);
    Bytes name = picture ? "" : p.substr(p.rfind('/') + 1);
    return [this, b, picture, name, mine] {
      if (mine == turn && b && !b->empty()) copied(picture, *b, name);
    };
  });
}

// ---- somebody pastes
bool Board::put(const Clip &c) {
  if (!clipboard) return false;
  held = c;
  ours = true;
  tooBig("");
  turn++;
  Types types{fromUs};
  if (c.image) {
    if (c.body->size > 2 && !memcmp(c.body->data, "\xFF\xD8", 2)) types.push_back("image/jpeg");
    types.push_back("image/png");
  } else if (c.name.empty()) {
    types.insert(types.end(), texts.begin(), texts.end());
    if (c.look == Look::secret) types.push_back(kdeSecret);  // the history of KDE leaves it alone
  } else
    types.insert(types.end(), {uris, gnomeFiles});
  clipboard->offer(types);
  return true;
}
/// Making it can take a moment, so it may run on another thread.
Do Board::paste(const Bytes &type, std::function<void(const Bytes &)> give) {
  Clip c = held;
  if (!c.body || type == fromUs) return [give] { give(""); };
  if (type == kdeSecret) return [give] { give("secret"); };
  if (type == uris || type == gnomeFiles) {
    Bytes path = place(c);
    char *uri = path.empty() ? nullptr : g_filename_to_uri(path.c_str(), nullptr, nullptr);
    Bytes list = !uri ? "" : type == uris ? Bytes(uri) + "\r\n" : "copy\n" + Bytes(uri);
    g_free(uri);
    return [give, list] { give(list); };
  }
  return [give, c, type] {
    Bytes b = c.text();
    give(type == "image/png" && !b.starts_with("\x89PNG") ? encodePng(b) : b);
  };
}

// ---- a file can only be pasted from a place, under its own name
static Bytes filesFolder() {
  return placeFor("XDG_CACHE_HOME", ".cache");
}
static void each(const Bytes &folder, const std::function<void(const Bytes &)> &act) {
  DIR *d = opendir(folder.c_str());
  if (!d) return;
  while (dirent *e = readdir(d))
    if (Bytes n = e->d_name; n != "." && n != "..") act(folder + "/" + n);
  closedir(d);
}
static void wipe(const Bytes &own) {
  each(own, [](const Bytes &f) { unlink(f.c_str()); });
  rmdir(own.c_str());
}
Bytes Board::place(const Clip &c) {
  if (auto i = files.find(c.id); i != files.end() && !access(i->second.c_str(), F_OK))
    return i->second;
  Bytes own = filesFolder() + "/" + hex(c.id.substr(0, 4)), path = own + "/" + c.name;
  makeFolders(own);
  int f = open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC | O_NOFOLLOW, 0600);
  if (f < 0) return "";
  bool ok = writeAll(f, c.text());
  if (close(f) || !ok) {
    wipe(own);
    return "";
  }
  return files[c.id] = path;
}
/// Only files that can still be pasted keep their place.
void Board::tidy(const std::vector<Clip> &kept) {
  static bool first = true;
  if (std::exchange(first, false))  // what the last run left could still be pasted for a day
    each(filesFolder(), [](const Bytes &own) {
      struct stat s;
      if (!stat(own.c_str(), &s) && S_ISDIR(s.st_mode) && wallMs() / 1000 - s.st_mtime > 86400)
        wipe(own);
    });
  std::erase_if(files, [&](auto &f) {
    if (ours && f.first == held.id) return false;
    for (auto &c : kept)
      if (c.id == f.first) return false;
    wipe(f.second.substr(0, f.second.rfind('/')));
    return true;
  });
}
