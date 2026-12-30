// What the app does. The rules are the ones of mac/Sources/Shlorp/Model.swift.
#include "app.h"
#include <algorithm>
#include <utility>

App *app;

bool wantsNoMotion() {
  BOOL on = TRUE;
  SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &on, 0);
  return !on;
}
static Pic picture(int id) {
  Bytes b = resource(id);
  return decode(b.data(), b.size());
}

App::App(Circle c, Bytes name_)
    : name(tidy(name_)), link(std::move(c), name_, windows), dog(picture(1)), dogBlink(picture(2)) {
  link.save = save;
  link.announce = [this] { announce(name, link.circle.port, link.circle.id); };
  link.changed = [this] {
    if (link.pairing != Link::off) news.reset();
    refreshFace();
  };
  link.arrived = [this](const Clip &c) { arrived(c); };
  link.joined = [this](const Device &d) {
    size_t n = link.circle.devices.size();
    tell(d.name + " is connected",
         n == 1 ? "Copy here, paste there" : "Copy on one, paste on all " + std::to_string(n + 1));
  };
  board.copied = [this](bool image, Bytes b, Bytes name) {
    Clip c(image, std::move(b), "", "", 0, std::move(name));
    add(c);
    link.send(c);
  };
  board.tooBig = [this] { tell("Too big to send", "The limit is 64 MB"); };
}

// ---- copies
void App::arrived(const Clip &c) {
  board.read();  // something copied here a moment ago must not be lost under this one
  add(c);
  // it waited too long, or while something newer was copied
  if (history.clips[0].id != c.id || c.late) return;
  bool put = board.put(c);
  if (open) return;
  if (!put) return tell(c.title, "It is in the list, the clipboard is busy", c.id);
  bool several = link.circle.devices.size() > 1;
  tell(c.title, several ? "Ready to paste, from " + c.from : "Ready to paste", c.id);
}
void App::add(const Clip &c) {
  history.add(c);
  if (c.image)
    background([this, c]() -> Do {
      Pic p = decode(c.body->data, c.body->size, 84);
      return [this, p, id = c.id] {
        if (p.w) thumbs[id] = p;
        dirty = true;
      };
    });
  bool first = rows.empty() || selected == rows[0].id;
  refresh();
  if (first && !rows.empty()) selected = rows[0].id;
  std::erase_if(thumbs, [&](auto &t) {
    return std::none_of(history.clips.begin(), history.clips.end(),
                        [&](auto &c) { return c.id == t.first; });
  });
  link.keepWaiting(history.clips);
  board.tidy(history.clips);
}
void App::refresh(bool animated) {
  rows = history.search(query);
  dirty = true;
  if (face == Face::list) refreshFace(animated);
}
void App::setQuery(Bytes q) {
  query = std::move(q);
  refresh(false);  // typing is never made to wait for a movement
  selected = rows.empty() ? "" : rows[0].id;
  scroll = 0;
  speakRow();
}
int App::at() const {
  for (size_t i = 0; i < rows.size(); i++)
    if (rows[i].id == selected) return int(i);
  return -1;
}
/// With the keyboard it closes at once: the next key is Paste, and belongs to the app you were in.
void App::copySelected(bool byKeyboard) {
  int i = at();
  if (!justCopied.empty() || i < 0) return;
  if (!board.put(rows[size_t(i)])) return tell("The clipboard is busy", "Try again in a moment");
  speak("Copied");
  if (byKeyboard) return close(false);
  justCopied = selected;
  dirty = true;
  after(320, [this] {  // long enough to see it happened
    justCopied.clear();
    close();
  });
}
/// From the menu of a row: only there, and as a new copy, so it is on top on that device.
void App::sendTo(const Clip &c, std::vector<Bytes> to) {
  Clip n = c;
  n.id = randomBytes(16);
  n.date = wallMs();
  link.send(n, &to);
  justSent = c.id;
  dirty = true;
  after(1200, [this, id = c.id] {
    if (justSent == id) {
      justSent.clear();
      dirty = true;
    }
  });
}
void App::clear() {
  history.clips.clear();
  thumbs.clear();
  link.keepWaiting({});
  board.tidy({});
  refresh();
}

// ---- what is open
void App::move(int by) {
  if (rows.empty()) return;
  int i = std::clamp(std::max(0, at()) + by, 0, int(rows.size()) - 1);
  selected = rows[size_t(i)].id;
  float top = rowHeight * float(i), view = listBox().h - 48;
  if (top < scroll) scroll = top;
  if (top + rowHeight > scroll + view) scroll = top + rowHeight - view;
  dirty = true;
  speakRow();
}
void App::openUp(bool tray, bool animated) {
  news.reset();
  under = tray;
  link.check();
  open = true;
  query.clear();
  scroll = 0;
  refresh();
  selected = rows.empty() ? "" : rows[0].id;
  if (link.pairing != Link::off)
    link.stopPairing();
  else
    refreshFace(animated);
  checkForUpdate();
}
void App::close(bool animated) {
  open = false;
  news.reset();
  if (link.pairing != Link::off)
    link.stopPairing();
  else
    refreshFace(animated);
}
/// The keyboard way: opens at once.
void App::toggle() {
  face == Face::list ? close(false) : openUp(false, false);
}
void App::trayClicked() {
  if (steadyMs() - lostFocus < 500) return;
  face == Face::list &&under ? close() : openUp(true);
}
void App::addDevice() {
  bool u = under;
  close(false);
  under = u;
  browseAgain();
  link.startPairing();
}
void App::browseAgain() {
  browse([this](std::map<Bytes, Found> all) { link.around(std::move(all)); });
}
void App::tell(Bytes title, Bytes detail, Bytes clip) {
  news = News{++newsCount, std::move(title), std::move(detail), std::move(clip)};
  if (!open && link.pairing == Link::off) under = false;
  speak(news->title + ". " + news->detail);
  refreshFace();
  dirty = true;
  after(3000, [this, id = news->id] { endNews(id); });
}
void App::endNews(int id) {
  if (!news || news->id != id) return;
  if (face == Face::news && over >= 0)  // the mouse is on it: then it stays
    return after(400, [this, id] { endNews(id); });
  news.reset();
  refreshFace();
}
void App::refreshFace(bool animated) {
  Face next = link.pairing == Link::comparing ? Face::code
              : link.pairing != Link::off     ? Face::looking
              : open                          ? Face::list
              : news                          ? Face::news
                                              : Face::idle;
  dirty = true;
  auto [w, h] = sizeOf(next);
  if (next == face && w == toW && h == toH) return;
  show(next, animated && !wantsNoMotion());
}

void App::speakRow() {
  int i = at();
  if (face == Face::list)
    speak(i < 0 ? "Nothing found"
                : rows[size_t(i)].title + ", " + std::to_string(i + 1) + " of " +
                      std::to_string(rows.size()));
}

// ---- updates: fetched quietly, and only what our own key has signed
/// The tests have their own list and key.
static Bytes updateFrom(const wchar_t *name, const char *real) {
#ifdef DEBUG
  wchar_t s[512];
  if (GetEnvironmentVariableW(name, s, 512)) return narrow(s);
#endif
  (void)name;
  return real;
}
/// Called often, looks at most once an hour. Without a connection it tries again the next time.
void App::checkForUpdate(bool asked) {
  if (update) return;
  askedForUpdate |= asked;
  if (checking || (!asked && checkedAt && steadyMs() - checkedAt < 3600 * 1000)) return;
  checking = true;
  background([this]() -> Do {
    std::optional<Update> u;
    Bytes file, from = updateFrom(L"SHLORP_UPDATES", SHLORP_UPDATES);
    auto list = download(wide(from), 64 << 10);
    bool online = list.has_value(), failed = !online;
    if (list)
      if ((u = newer(*list, unhex(updateFrom(L"SHLORP_KEY", SHLORP_KEY)), "windows",
                     SHLORP_BUILD))) {
        if (from != SHLORP_UPDATES)
          u->url = from.substr(0, from.rfind('/')) + u->url.substr(u->url.rfind('/'));
        auto b = download(wide(u->url), 64 << 20);
        if (b && b->size() == u->size && hex(sha256(*b)) == u->sum)
          file = std::move(*b);
        else
          u.reset(), failed = true;
      }
    return [this, u, file, online, failed] {
      bool wanted = std::exchange(askedForUpdate, false);
      checking = false;
      if (online) checkedAt = steadyMs();
      if (u) {
        update = u;
        updateFile = file;
        if (open) return refreshFace();  // the list has a row for it
        tell("Shlorp " + u->version + " is ready", "Click to update");
      } else if (wanted && failed)
        tell("Could not look for updates", "Is this PC online?");
      else if (wanted)
        tell("Shlorp " SHLORP_VERSION, "You have the newest version");
    };
  });
}
