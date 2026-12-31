// A menu inside our own window. The ones of GTK are windows too, and next to a layer of Wayland, or
// while we hold the keyboard of X11, they do not always open.
#include "linux.h"
#include <algorithm>
#include <cairo.h>
#include <cmath>

static constexpr float width = 236, rowTall = 32, lineTall = 11, edge = 6, room = 24;
static std::vector<std::vector<Item>> open;  // the menu, and the one that opened out of it
static int chosen = -1;
static Box place;
static Canvas card;

static float tall(const Item &i) {
  return i.title.empty() ? lineTall : rowTall;
}
static bool canChoose(const Item &i) {
  return i.act || !i.inside.empty();
}
static void show(std::vector<Item> items) {
  open.push_back(std::move(items));
  chosen = -1;
  place.h = 2 * edge;
  for (auto &i : open.back())
    place.h += tall(i);
  // shortcut: past about 14 devices the last ones do not fit, then it has to scroll
  place.y = std::max(0.f, std::min(place.y, windowTall - place.h - room));
  app->dirty = true;
}
void popUp(std::vector<Item> items) {
  open.clear();
  auto [x, y] = mousePlace();
  Box shape = shapePlace();
  place = {std::clamp(x - width / 2, shape.x + 8, shape.right() - width - 8), y + 10, width, 0};
  show(std::move(items));
}
bool menuIsOpen() {
  return !open.empty();
}
Box menuPlace() {
  return menuIsOpen() ? place : Box{};
}
void closeMenu() {
  if (open.empty()) return;
  open.clear();
  card.release();
  app->dirty = true;
}
static void choose(int i) {
  if (i < 0 || !canChoose(open.back()[size_t(i)])) return;
  Item item = open.back()[size_t(i)];
  if (item.inside.empty()) {
    closeMenu();
    return item.act();
  }
  // in the same place, with a way back
  item.inside.insert(item.inside.begin(), {{"‹  " + item.title, [] {}, {}, {}}, {}});
  show(item.inside);
}
static void back() {
  auto before = open.size() > 1 ? open.front() : std::vector<Item>();
  closeMenu();
  if (!before.empty()) show(before);
}
static void act(int i) {
  if (i == 0 && open.size() > 1) return back();
  choose(i);
}
static int rowAt(float x, float y) {
  if (!place.has(x, y)) return -1;
  float top = place.y + edge;
  for (size_t i = 0; i < open.back().size(); i++) {
    float h = tall(open.back()[i]);
    if (y >= top && y < top + h) return canChoose(open.back()[i]) ? int(i) : -1;
    top += h;
  }
  return -1;
}
static void select(int i) {
  if (i == chosen) return;
  chosen = i;
  app->dirty = true;
}

void menuMoved(float x, float y) {
  select(rowAt(x, y));
}
void menuPressed(float x, float y) {
  if (!place.has(x, y)) closeMenu();
}
void menuReleased(float x, float y) {
  act(rowAt(x, y));
}
void menuKey(Press k) {
  auto &items = open.back();
  int n = int(items.size()), by = k == Press::down ? 1 : k == Press::up ? -1 : 0;
  if (k == Press::esc) return back();
  if (k == Press::enter) return act(chosen);
  if (!by) return;
  int i = chosen < 0 && by < 0 ? n : chosen;
  do
    i = (i + by + n) % n;
  while (!canChoose(items[size_t(i)]));
  select(i);
  speak(items[size_t(i)].title);
}

/// Draws it into `c`, where one is a point of the window.
void drawMenu(cairo_t *c) {
  if (open.empty()) return;
  card.scale = app->canvas.scale;
  card.begin(int(place.w + 2 * room), int(place.h + 2 * room));
  Box b{room, room, place.w, place.h};
  for (int i = 10; i--;) {
    float d = float(i) * 1.6f;
    card.round({b.x - d, b.y - d + 5, b.w + 2 * d, b.h + 2 * d}, 14 + d, {0, 0, 0, .05f});
  }
  card.round(b, 14, Color::rgb(0x1E1E1E));
  card.round(b, 14, Color::white(.1f), true);
  auto &items = open.back();
  bool checks = std::any_of(items.begin(), items.end(), [](auto &i) { return i.checked; });
  float y = b.y + edge, left = checks ? 34 : 13;
  for (size_t i = 0; i < items.size(); i++) {
    auto &it = items[i];
    Box row{b.x + edge, y, b.w - 2 * edge, tall(it)};
    y += row.h;
    if (it.title.empty()) {
      card.round({row.x + 8, row.y + 5, row.w - 16, 1}, 0, Color::white(.1f));
      continue;
    }
    if (int(i) == chosen) card.round(row, 9, Color::white(.12f));
    if (it.checked.value_or(false)) card.icon(Icon::check, row.x + 10, row.y + 9, 14, green);
    card.text(it.title, {row.x + left, row.y, row.w - left - 24, row.h}, 13.5f, 400,
              canChoose(it) ? Color::white() : soft);
    if (!it.inside.empty())
      card.text("›", {row.x, row.y - 1, row.w - 12, row.h}, 16, 400, soft, right);
  }
  card.end();
  cairo_save(c);
  cairo_translate(c, place.x - room, place.y - room);
  cairo_scale(c, 1 / card.scale, 1 / card.scale);
  cairo_set_source_surface(c, drawn(card), 0, 0);
  cairo_paint(c);
  cairo_restore(c);
}
