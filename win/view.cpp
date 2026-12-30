// What is inside the shape. Sizes are in points, from the top left of the shape.
#include "app.h"
#include <algorithm>

Box App::listBox() const {
  float todo = (link.circle.devices.empty() ? 44.f : 0) + (update ? 44.f : 0);
  return {0, 88 + todo, 400, listHeight() - 88 - todo};
}
float App::listHeight() const {
  float todo = (link.circle.devices.empty() ? 44.f : 0) + (update ? 44.f : 0);
  // next to the clock it hangs from its bottom, and what you type has to stay in its place
  size_t n = under ? history.clips.size() : rows.size();
  float inside = n ? rowHeight * float(n) + 16 : query.empty() ? 240 : 84;
  return std::min(414.f, 88 + todo + inside);
}
bool App::isPressed(const Box &) const {
  return pressed == int(hits.size()) && over == pressed;
}
void App::button(Box b, const Bytes &title, bool main, Do act) {
  bool p = isPressed(b);
  canvas.press(b, p);
  canvas.round(b, 12, main ? green : Color::white(.13f));
  canvas.text(title, b, 14, 500, main ? onGreen : Color::white(), center);
  canvas.press(b, false);
  hits.push_back({b, std::move(act)});
}
void App::todo(Box b, const Bytes &what, const Bytes &how, Do act) {
  bool p = isPressed(b);
  canvas.press(b, p);
  canvas.round(b, 11, Color::white(.1f));
  canvas.text(what, {b.x + 12, b.y, b.w - 90, b.h}, 13, 400, Color::white());
  canvas.text(how, {b.x + 12, b.y, b.w - 24, b.h}, 13, 500, green, right);
  canvas.press(b, false);
  hits.push_back({b, std::move(act)});
}
void App::husky(float x, float y, float s) {
  canvas.pic(blink ? dogBlink : dog, {x, y, s, s}, 0, true);
}
void App::glyph(const Clip &c, float x, float y) {
  Box b{x, y, 28, 28};
  auto t = thumbs.find(c.id);
  if (c.look == Look::color)
    canvas.round(b, 8, Color::rgb(c.rgb));
  else if (t != thumbs.end())
    canvas.pic(t->second, b, 8);
  else {
    canvas.round(b, 8, Color::white(.1f));
    if (!c.image)
      canvas.icon(c.look == Look::link   ? Icon::link
                  : c.look == Look::code ? Icon::code
                  : c.look == Look::file ? Icon::file
                                         : Icon::text,
                  x + 6, y + 6, 16, Color::white(.78f));
  }
  canvas.round(b, 8, Color::white(.08f), true);
}
static Bytes age(int64_t date) {
  int64_t s = (wallMs() - date) / 1000;
  return s < 60      ? "now"
         : s < 3600  ? std::to_string(s / 60) + "m"
         : s < 86400 ? std::to_string(s / 3600) + "h"
                     : std::to_string(s / 86400) + "d";
}
Bytes App::status() const {
  auto &all = link.circle.devices;
  size_t nearby = 0;
  for (auto &d : all)
    nearby += link.isNear(d.id);
  if (all.empty()) return "Only this PC";
  if (all.size() == 1) return nearby ? all[0].name : all[0].name + " is away";
  return !nearby ? "All away"
         : nearby == all.size()
             ? std::to_string(nearby) + " devices"
             : std::to_string(nearby) + " of " + std::to_string(all.size()) + " near";
}
void App::paint(Box b) {
  switch (face) {
    case Face::idle:
      break;
    case Face::news:
      if (news) paintNews(b);
      break;
    case Face::list:
      paintList(b);
      break;
    case Face::looking:
      paintLooking(b);
      break;
    case Face::code:
      paintCode(b);
      break;
  }
}

void App::paintNews(Box b) {
  husky(b.x + 18, b.y + 15, 32);
  float wide = b.w - 62 - 18;
  const Clip *c = nullptr;
  for (auto &x : history.clips)
    if (x.id == news->clip && (x.look == Look::color || thumbs.count(x.id))) c = &x;
  if (c) {
    glyph(*c, b.right() - 46, b.y + 17);
    wide -= 40;
  }
  canvas.text(news->title, {b.x + 62, b.y + 13, wide, 19}, 14, 600, Color::white());
  canvas.text(news->detail, {b.x + 62, b.y + 32, wide, 17}, 12.5f, 400, soft);
  hits.push_back({b, [this] { openUp(false); }});
}

void App::paintList(Box b) {
  Box gear{b.right() - 39, b.y + 9, 30, 30};
  float room = b.w - 66 - (isAlpha ? 46 : 0);
  canvas.text(status(), {b.x + 18, b.y + 4, room, 40}, 12, 500, soft);
  if (isAlpha) canvas.text("Alpha", {gear.x - 44, b.y + 4, 38, 40}, 12, 500, soft, right);
  bool on = over == int(hits.size());
  if (on) canvas.round(gear, 9, Color::white(.1f));
  canvas.icon(Icon::gear, gear.x + 7, gear.y + 7, 16, on ? Color::white() : soft);
  hits.push_back({gear, [this] { menu(); }});

  canvas.icon(Icon::search, b.x + 19, b.y + 56, 16, soft);
  Box field{b.x + 45, b.y + 44, b.w - 70, 40};
  float typed = canvas.text(query, field, 17, 400, Color::white());
  if (query.empty())
    canvas.text("Search", {field.x + 2, field.y, 200, 40}, 17, 400, Color::white(.55f));
  float caret = field.x + (query.empty() ? 0 : std::min(typed, field.w));
  canvas.round({caret, b.y + 54, 1.5f, 20}, .75f, green);

  float y = b.y + 87;
  if (update) {
    todo({b.x + 7, y, b.w - 14, 38}, "Shlorp " + update->version + " is ready", "Restart",
         [this] { install(); });
    y += 44;
  }
  if (link.circle.devices.empty())
    todo({b.x + 7, y, b.w - 14, 38}, "Get copies from your other devices", "Add",
         [this] { addDevice(); });

  Box list = listBox();
  list.x += b.x;
  list.y += b.y;
  if (!rows.empty()) {
    paintRows(b, list);
  } else if (query.empty()) {
    float top = list.y + list.h / 2 - 72;
    husky(b.x + b.w / 2 - 32, top, 64);
    canvas.text("Nothing here yet", {b.x, top + 73, b.w, 20}, 15, 600, Color::white(), center);
    canvas.text("What you copy shows up here", {b.x, top + 95, b.w, 18}, 13, 400, soft, center);
  } else {
    canvas.text("Nothing found", {b.x, list.y + list.h / 2 - 30, b.w, 20}, 15, 600, Color::white(),
                center);
  }
}

void App::paintRows(Box all, Box list) {
  float tall = rowHeight * float(rows.size());
  bool scrolls = tall + 16 > list.h;
  scroll = scrolls ? std::clamp(scroll, 0.f, tall + 28 - list.h) : 0;
  canvas.clip(list);
  for (size_t i = size_t(scroll / rowHeight); i < rows.size(); i++) {
    Box r{all.x + 7, list.y + 4 + rowHeight * float(i) - scroll, all.w - 14, rowHeight};
    if (r.y > list.bottom()) break;
    const Clip &c = rows[i];
    bool chosen = c.id == selected;
    if (chosen) canvas.round(r, 11, Color::white(.13f));
    glyph(c, r.x + 11, r.y + 8);

    // At the end: what just happened, or what Enter does, or how old it is.
    Box end{r.right() - 91, r.y, 80, rowHeight};
    float used = 0;
    bool waits = link.isWaiting(c), sent = c.id == justSent && !waits;
    if (c.id == justCopied || sent) {
      used = canvas.text(sent ? "Sent" : "Copied", end, 12, 400, Color::white(), right) + 19;
      canvas.icon(Icon::check, end.right() - used, r.y + 15, 14, Color::white());
    } else if (waits) {
      used = 16;
      canvas.icon(Icon::clock, end.right() - used, r.y + 14, 16, amber);
    } else if (chosen) {
      used = canvas.text("Copy", end, 12, 400, Color::white(), right) + 17;
      canvas.icon(Icon::enter, end.right() - used, r.y + 16, 13, Color::white());
    } else {
      used = canvas.text(age(c.date), end, 12, 400, soft, right);
    }
    canvas.text(c.title, {r.x + 50, r.y, r.w - 50 - used - 22, rowHeight}, 14, 400, Color::white());

    Box seen = r;  // a row that is half out of sight can only be clicked where it shows
    seen.y = std::max(r.y, list.y);
    seen.h = std::min(r.bottom(), list.bottom()) - seen.y;
    auto copy = [this, id = c.id] {
      selected = id;
      copySelected();
    };
    hits.push_back({seen, copy, int(i)});
  }
  canvas.unclip();
  if (scrolls) canvas.fade(all, builtUnder, list.y + list.h * .88f);
}

void App::paintLooking(Box b) {
  auto found = link.found();
  bool asks = link.pairing == Link::asking;
  float y = b.y + 18;
  if (found.empty()) {
    husky(b.x + b.w / 2 - 32, y, 64);
    y += 78;
  }
  Bytes title = found.empty()       ? "Open Shlorp on your other device"
                : found.size() == 1 ? "Is this yours?"
                                    : "Which one is yours?";
  Bytes detail = asks ? "Now open Add a device there"
                 : found.empty()
                     ? "Stay on the same Wi-Fi. If Windows asks about the network, choose Allow."
                     : "Found on your Wi-Fi";
  canvas.text(title, {b.x + 10, y, b.w - 20, 24}, 18, 600, Color::white(), center, false, -.2f);
  canvas.text(detail, {b.x + 22, y + 29, b.w - 44, 60}, 14, 400, soft, center, true);
  y += 64;

  // shortcut: the first five, scroll if anyone ever has more new devices at once
  for (size_t i = 0; i < found.size() && i < 5; i++, y += 50) {
    const Found &f = found[i];
    Box r{b.x + 22, y, b.w - 44, 44};
    bool waits = asks && f.name == link.askingName, p = isPressed(r);
    canvas.press(r, p);
    canvas.round(r, 12, Color::white(.1f));
    canvas.icon(f.kind == phone ? Icon::phone : Icon::laptop, r.x + 14, r.y + 13, 18,
                Color::white());
    canvas.text(f.name, {r.x + 43, r.y, r.w - 130, 44}, 14, 500, Color::white());
    canvas.text(waits ? "Waiting" : "Connect", {r.x, r.y, r.w - 14, 44}, 13, 500,
                waits ? soft : green, right);
    canvas.press(r, false);
    auto connect = [this, id = f.id, waits] {
      if (!waits) link.pair(id);
    };
    hits.push_back({r, connect});
  }
  button({b.x + 22, b.bottom() - 58, b.w - 44, 38}, asks ? "Cancel" : "Not now", false,
         [this] { close(); });
}

void App::paintCode(Box b) {
  canvas.text("Same number on both?", {b.x + 10, b.y + 18, b.w - 20, 24}, 18, 600, Color::white(),
              center, false, -.2f);
  canvas.text(link.code.substr(0, 3) + " " + link.code.substr(3),
              {b.x + 10, b.y + 54, b.w - 20, 58}, 46, 500, Color::white(), center, false, -1);
  float y = b.bottom() - 58, half = (b.w - 44 - 8) / 2;
  if (link.agreed) {
    canvas.text("Now press Connect there", {b.x + 22, y, b.w - 44, 38}, 14, 400, soft, center);
    return;
  }
  button({b.x + 22, y, half, 38}, "No", false, [this] { close(); });
  button({b.x + 30 + half, y, half, 38}, "Connect", true, [this] { link.confirm(); });
}

/// The husky blinks now and then, unless Windows is asked to keep still.
void App::startBlinking() {
  int turn = ++blinkTurn;
  blink = false;
  if (face == Face::idle || wantsNoMotion()) return;
  after(900 + int(uint8_t(randomBytes(1)[0])) * 10, [this, turn] {
    if (turn != blinkTurn) return;
    blink = dirty = true;
    after(130, [this, turn] {
      if (turn == blinkTurn) {
        dirty = true;
        startBlinking();
      }
    });
  });
}
