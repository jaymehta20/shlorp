// What the app does. The rules are the ones of mac/Sources/Shlorp/Model.swift.
#include "app.h"
#include <algorithm>

App *app;

static Pic picture(int id) {
  Bytes b = resource(id);
  return decode(b.data(), b.size());
}

App::App(Circle c, Bytes name_)
    : name(tidy(name_)),
      link(std::move(c), tidy(name_), windows),
      dog(picture(1)),
      dogBlink(picture(2)),
      qr(picture(4)) {
  link.save = save;
  link.announce = [this] { announce(name, link.circle.port, link.circle.id); };
  link.changed = [this] {
    if (link.pairing != Link::off) news.reset();
    refreshFace();
    keepQueue();
  };
  link.arrived = [this](const Clip &c) { arrived(c); };
  link.moved = [this] { dirty |= face == Face::list || face == Face::news; };
  link.ended = [this](const Bytes &id, Ended how, std::vector<Bytes> paths) {
    ended(id, how, std::move(paths));
  };
  link.joined = [this](const Device &d) {
    size_t n = link.circle.devices.size();
    if (n == 1) {
      lesson = Lesson::copy;  // it says who is connected
      return refreshFace();
    }
    tell(d.name + " is connected", "Copy on one, paste on all " + std::to_string(n + 1));
  };
  board.copied = [this](const Clip &c) {
    add(c);
    if (c.look == Look::secret) return;
    link.send(c);
    if (lesson != Lesson::copy || link.circle.devices.empty()) return;
    lesson = Lesson::shortcut;
    auto &first = link.circle.devices[0];
    if (!open)
      tell(c.title, (!link.isNear(first.id) ? "Waiting for "
                     : c.big || c.source    ? "Now get it on "
                                            : "Sent to ") +
                        first.name);
  };
  board.tooBig = [this](Bytes name) {  // the list says so: a copy is not always to send
    if (name == tooBig) return;
    tooBig = std::move(name);
    if (face == Face::list) refreshFace();
  };
  readHistory();
}
void App::copyExample() {
  Clip c(false, example);
  board.put(c);
  board.copied(c);
}
void App::skipLesson() {
  lesson = Lesson::none;
  tell("You’re all set", howToOpen());
}

// ---- copies
void App::arrived(const Clip &c) {
  board.read();  // something copied here a moment ago must not be lost under this one
  add(c);
  if (c.big) {
    // who copies a file often only moves it, so that is no news
    if (!c.isMeant()) return;
    get(c);
    if (!open && !c.late)
      tell(c.title, amount(c.big->size) + " from " + c.from + " is coming", c.id);
    return;
  }
  // it waited too long, or while something newer was copied
  if (history.clips[0].id != c.id || c.late) return;
  bool several = link.circle.devices.size() > 1;
  board.put(
      c, [this, title = c.title, id = c.id, wasOpen = open,
          say = several ? "Ready to paste, from " + c.from : Bytes("Ready to paste")](bool there) {
        if (!there) {
          if (!open) tell(title, "It is in the list, the clipboard is busy", id);
        } else if (!wasOpen)
          tell(title, say, id);
      });
}
void App::get(const Clip &c) {
  troubles.erase(c.id);
  link.get(c, downloads());
  dirty = true;
}
void App::ended(const Bytes &id, Ended how, std::vector<Bytes> paths) {
  dirty = true;
  auto c =
      std::find_if(history.clips.begin(), history.clips.end(), [&](auto &c) { return c.id == id; });
  if (c == history.clips.end() || !c->big) return;
  if (how == Ended::sent) return sayOn(id);
  if (how == Ended::stopped) return;
  if (how == Ended::here) {
    c->big->paths = std::move(paths);
    // unless something was copied while it came
    bool isNewest = c == history.clips.begin();
    Clip it = *c;
    refresh();
    auto say = [this, id = it.id, title = it.title](bool there) {
      if (open && there && asked == id && selected == id && !peek)
        return closeSoon();  // that was Enter, and now it can be pasted
      if (!open) tell(title, there ? "Ready to paste" : "Saved in Downloads", id);
    };
    if (isNewest) return board.put(it, say);
    return say(false);
  }
  troubles[id] = how == Ended::gone     ? "Not there any more"
                 : how == Ended::noRoom ? "Not enough room"
                                        : "Could not be saved";
  if (!open) tell(c->title, troubles[id]);
}
void App::add(const Clip &c) {
  history.add(c);
  makeThumbs({c});
  bool first = (rows.empty() || selected == rows[0].id) && !peek;
  refresh();
  if (first && !rows.empty()) selected = rows[0].id;
  if (c.look == Look::secret || (c.byPhone && c.isCode())) {
    brief.insert(c.id);
    after(forgetAfter * 1000, [this, id = c.id] { remove(id); });
  }
  tidyUp();
}
/// One after the other: after a restart there can be a hundred.
void App::makeThumbs(std::vector<Clip> clips) {
  std::erase_if(clips, [](auto &c) { return !c.image; });
  if (clips.empty()) return;
  background([this, clips]() -> Do {
    for (auto &c : clips)
      if (Pic p = decode(c.body->data, c.body->size, 84); p.w)
        post([this, id = c.id, p = std::move(p)] {
          thumbs.try_emplace(id, p);
          dirty = true;
        });
    return [] {};
  });
}
/// What is not in the history any more leaves nothing behind.
void App::tidyUp() {
  auto gone = [&](const Bytes &id) {
    return std::none_of(history.clips.begin(), history.clips.end(),
                        [&](auto &c) { return c.id == id; });
  };
  std::erase_if(thumbs, [&](auto &t) { return gone(t.first); });
  std::erase_if(brief, gone);
  std::erase_if(troubles, [&](auto &t) { return gone(t.first); });
  keepHistory();
  link.keepWaiting(history.clips);
  keepQueue();
  board.tidy(history.clips);
}
/// What the clipboard has stays there.
void App::remove(const Bytes &id) {
  Bytes was = selected;
  int i = at();
  link.stopCarrying(id);
  history.remove(id);
  refresh();
  if (was == id) {
    i = std::min(i, int(rows.size()) - 1);
    selected = i < 0 ? "" : rows[size_t(i)].id;
    speakRow();
    if (peek) look();
  }
  tidyUp();
}
void App::refresh(bool animated) {
  rows = history.search(query);
  dirty = true;
  if (face == Face::list) refreshFace(animated);
}
void App::setQuery(Bytes q) {
  query = std::move(q);
  peek.reset();
  browsing = false;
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
  if (auto &c = rows[size_t(i)]; isFar(c)) {
    if (offer(c) == "Get") {
      asked = c.id;
      get(Clip(c));
    }
    return;
  }
  board.put(rows[size_t(i)], [this, byKeyboard, id = rows[size_t(i)].id](bool there) {
    if (!there) return tell("The clipboard is busy", "Try again in a moment");
    int now = at();
    if (!open || now < 0 || rows[size_t(now)].id != id) return;  // it took a while: moved on
    speak("Copied");
    if (byKeyboard) return close(false);
    closeSoon();
  });
}
/// Long enough to see it happened.
void App::closeSoon() {
  justCopied = selected;
  dirty = true;
  after(320, [this] {
    justCopied.clear();
    close();
  });
}
/// Somebody wants it there: as a new copy, so it is on top on that device.
void App::sendTo(const Clip &c, std::vector<Bytes> to) {
  Clip n = c.again();
  if (c.big) {  // the row shows how far it is, and the end of that says Sent
    for (auto &h : history.clips)
      if (h.id == c.id) h.id = n.id;
    if (selected == c.id) selected = n.id;
    refresh();
  } else {
    sayOn(c.id);
  }
  link.send(n, &to);
}
void App::sayOn(const Bytes &id) {
  justSent = id;
  dirty = true;
  after(1200, [this, id] {
    if (justSent == id) {
      justSent.clear();
      dirty = true;
    }
  });
}
void App::clear() {
  for (auto &c : std::vector(history.clips))
    if (c.big) link.stopCarrying(c.id);
  history.clips.clear();
  peek.reset();
  refresh();
  tidyUp();
}

Bytes App::offer(const Clip &c) const {
  if (c.big && link.progress(c.id)) return "Stop";
  if (isFar(c)) return link.canGet(c.id) ? "Get" : "";
  // files go nowhere by themselves, and neither does a secret
  if (c.look == Look::secret || (c.from.empty() && (c.look == Look::file || c.source)))
    return link.circle.devices.empty() ? "" : "Send";
  if (c.big) return "Show";
  Bytes to = c.opens();
  return to.empty() ? "" : to.starts_with("mailto:") ? "Mail" : "Open";
}
void App::takeOffer(const Clip &c) {
  Bytes what = offer(c);
  if (what == "Send") {
    std::vector<Bytes> to;
    for (auto &d : link.circle.devices)
      if (!d.muted) to.push_back(d.id);
    speak("Sent");
    sendTo(c, to);
  } else if (what == "Get") {
    get(c);
  } else if (what == "Stop") {
    link.stopCarrying(c.id);
  } else if (what == "Show") {
    close(false);
    showFiles(c.big->paths);
  } else if (!what.empty()) {
    Bytes to = c.opens();  // closing may forget the copy
    close(false);
    openLink(to);
  }
}

// ---- what is open
void App::move(int by) {
  if (rows.empty()) return;
  int i = std::clamp(std::max(0, at()) + by, 0, int(rows.size()) - 1);
  selected = rows[size_t(i)].id;
  float top = rowHeight * float(i), view = listBox().h - 48;
  if (top < scroll) scroll = top;
  if (top + rowHeight > scroll + view) scroll = top + rowHeight - view;
  browsing = dirty = true;
  speakRow();
  if (peek) look();
}
void App::openUp(bool tray, bool animated) {
  news.reset();
  under = tray;
  if (lesson == Lesson::copy) lesson = Lesson::shortcut;
  link.check();
  open = true;
  query.clear();
  peek.reset();
  browsing = false;
  scroll = 0;
  refresh();
  selected = rows.empty() ? "" : rows[0].id;
  asked.clear();
  if (link.pairing != Link::off)
    link.stopPairing();
  else
    refreshFace(animated);
  checkForUpdate();
}
void App::close(bool animated) {
  if (lesson == Lesson::copy) lesson = Lesson::shortcut;
  open = false;
  peek.reset();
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
  if (lesson == Lesson::shortcut && !news->clip.empty())  // the first one that came back
    return skipLesson();
  news.reset();
  refreshFace();
}
void App::refreshFace(bool animated) {
  Face next = link.pairing == Link::comparing                          ? Face::code
              : link.pairing != Link::off                              ? Face::looking
              : open                                                   ? Face::list
              : news                                                   ? Face::news
              : lesson == Lesson::copy && !link.circle.devices.empty() ? Face::first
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
