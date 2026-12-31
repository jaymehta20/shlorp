// Mouse and keys.
#include "app.h"

int App::hitAt(float x, float y) const {
  for (size_t i = hits.size(); i--;)
    if (hits[i].box.has(x, y)) return int(i);
  return -1;
}
/// really: rows sliding under a still mouse must not steal the selection.
void App::mouseMoved(float x, float y, bool really) {
  int h = hitAt(x, y);
  if (really && h >= 0 && hits[size_t(h)].row >= 0 && size_t(hits[size_t(h)].row) < rows.size()) {
    auto &id = rows[size_t(hits[size_t(h)].row)].id;
    if (id != selected) {
      selected = id;
      dirty = true;
    }
  }
  if (h != over) {
    over = h;
    dirty = true;
  }
}
void App::mouseLeft() {
  if (over < 0) return;
  over = -1;
  dirty = true;
}
void App::mouseDown(float x, float y) {
  over = pressed = hitAt(x, y);
  dirty = true;
}
void App::mouseUp(float x, float y) {
  int h = hitAt(x, y), p = pressed;
  pressed = -1;
  dirty = true;
  if (h >= 0 && h == p) Do(hits[size_t(h)].act)();
}

/// False when it has no meaning here.
bool App::key(Press k) {
  if (k == Press::esc) {
    if (peek) return stopLooking(), true;
    query.empty() || face != Face::list ? close(false) : setQuery("");
    return true;
  }
  if (face != Face::list) return false;
  switch (k) {
    case Press::esc:
      break;
    case Press::down:
      move(1);
      break;
    case Press::up:
      move(-1);
      break;
    case Press::pageDown:
      peek ? scrollBy(peek->tall * .9f) : move(6);
      break;
    case Press::pageUp:
      peek ? scrollBy(peek->tall * -.9f) : move(-6);
      break;
    case Press::enter:
      copySelected(true);
      break;
    case Press::offer:
      if (int i = at(); i >= 0) takeOffer(Clip(rows[size_t(i)]));
      break;
    case Press::remove:  // the caret is always at the end, so it cannot mean a letter
      if (!selected.empty()) remove(Bytes(selected));
      break;
    case Press::clear:
      setQuery("");
      break;
    case Press::back:
    case Press::backWord: {
      if (query.empty()) break;
      Bytes q = query;
      if (k == Press::backWord) {
        while (!q.empty() && q.back() == ' ')
          q.pop_back();
        while (!q.empty() && q.back() != ' ')
          q.pop_back();
      } else {
        while (!q.empty() && (uint8_t(q.back()) & 0xC0) == 0x80)
          q.pop_back();
        if (!q.empty()) q.pop_back();
      }
      setQuery(q);
      break;
    }  // shortcut: the caret is always at the end; a real text field if anyone misses it
  }
  return true;
}
void App::scrollBy(float points) {
  (peek ? peek->scroll : scroll) += points;
  dirty = true;
}
/// Also what was pasted.
void App::typed(const Bytes &text) {
  if (text == " " && space()) return;
  if (face != Face::list || query.size() >= 200) return;
  Bytes t = text;
  std::erase_if(t, [](char c) { return uint8_t(c) < 32 || c == 127; });
  if (t.size() > 200) {
    size_t end = 200;
    while (end && (uint8_t(t[end]) & 0xC0) == 0x80)
      end--;  // not in the middle of a letter
    t.resize(end);
  }
  if (!t.empty()) setQuery(query + t);
}
