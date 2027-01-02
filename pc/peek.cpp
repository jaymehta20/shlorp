// One copy, big: what Space shows. The rules are the ones of mac/Sources/Shlorp/Peek.swift.
#include "app.h"
#include <algorithm>

static constexpr float inside = Peek::width - 24, tallest = 470, letters = 14.5f, foot = 46;

static Bytes digits(size_t n) {  // 1,859
  Bytes s = std::to_string(n);
  for (size_t i = s.size(); i > 3; i -= 3)
    s.insert(i - 3, ",");
  return s;
}
Bytes amount(uint64_t n) {
  if (n < 1000) return std::to_string(n) + (n == 1 ? " byte" : " bytes");
  if (n < 999'500) return std::to_string((n + 500) / 1000) + " KB";
  bool isHuge = n >= 999'950'000;
  uint64_t tenths = isHuge ? (n + 50'000'000) / 100'000'000 : (n + 50'000) / 100'000;
  return std::to_string(tenths / 10) + (tenths % 10 ? "." + std::to_string(tenths % 10) : "") +
         (isHuge ? " GB" : " MB");
}

Bytes words(const Progress &p) {
  Bytes done = amount(p.done), all = amount(p.total);
  if (done.substr(done.find(' ')) == all.substr(all.find(' '))) done.resize(done.find(' '));
  Bytes much = done + " of " + all;
  if (p.waits) return much + " · waiting";
  if (p.perSecond <= 0) return much;
  auto s = int64_t(double(p.total - p.done) / p.perSecond) + 1;
  return much + " · " +
         (s < 60 ? std::to_string(s) + " s left"
          : s < 3600
              ? std::to_string((s + 59) / 60) + " min left"
              : std::to_string(s / 3600) + " h " + std::to_string(s % 3600 / 60) + " min left");
}

/// Space: false when it belongs to the search.
bool App::space() {
  if (face != Face::list || rows.empty() || (!peek && !query.empty() && !browsing)) return false;
  peek ? stopLooking() : look();
  return true;
}
void App::look() {
  int i = at();
  if (i < 0) return stopLooking();
  Clip c = rows[size_t(i)];
  Peek next;
  next.clip = c;
  auto words = [&](std::string_view all) {
    size_t n = std::min<size_t>(all.size(), 6000);  // nobody reads on in here
    while (n && n < all.size() && (uint8_t(all[n]) & 0xC0) == 0x80)
      n--;  // not in the middle of a letter
    next.words = all.substr(0, n);
    next.tall = canvas.tall(next.words, inside - 24, letters) + 24;
  };
  if (c.look == Look::secret) {
    next.words = c.title;
    next.tall = 44;
    next.detail = "Kept secret";
  } else if (c.look == Look::color) {
    next.tall = 180;
    next.detail = c.title;
  } else if (c.image) {
    // the small picture knows how big the whole one is
    Pic small = thumbs.count(c.id) ? thumbs[c.id] : Pic{};
    float w = float(std::max(1, small.fullW)), h = float(small.fullH);
    next.tall = std::min(h / canvas.scale, inside * h / w);
    next.detail =
        (small.fullW ? std::to_string(small.fullW) + " × " + std::to_string(small.fullH) + ", "
                     : "") +
        amount(c.body->size);
    background([this, c, w = int(inside * canvas.scale), h = int(tallest * canvas.scale)]() -> Do {
      Pic p = decode(c.body->data, c.body->size, 0, w, h);
      return [this, p, id = c.id] {
        if (peek && peek->clip.id == id) peek->pic = p;
        dirty = true;
      };
    });
  } else if (c.big) {
    next.detail = amount(c.big->size);
    next.tall = rowHeight + 16;
  } else if (!c.parts.empty()) {
    next.tall = rowHeight * float(c.parts.size()) + 16;
    size_t size = 0;
    for (auto &p : c.parts)
      size += p.size;
    next.detail = std::to_string(c.parts.size()) + " files, " + amount(size);
  } else if (!c.name.empty()) {
    next.detail = amount(c.body->size);
    Bytes all = c.body->size < 1 << 20 ? c.text() : "";
    if (!all.empty() && all.find('\0') == Bytes::npos && isText(all)) {
      words(all);
      next.detail = c.name + ", " + next.detail;
    } else
      next.tall = rowHeight + 16;
  } else {
    std::string_view all(c.body->data, c.body->size);  // it can be 64 MB: not another copy
    words(all);
    auto n = size_t(
        std::count_if(all.begin(), all.end(), [](char c) { return (uint8_t(c) & 0xC0) != 0x80; }));
    next.detail = n == 1 ? "1 letter" : digits(n) + " letters";
  }
  next.all = next.tall;
  next.tall = std::clamp(next.tall, 44.f, tallest);
  peek = std::move(next);
  speak(peek->detail);
  refreshFace();
}
void App::stopLooking() {
  if (!peek) return;
  peek.reset();
  refreshFace();
}
float App::peekHeight() const {
  return 44 + peek->tall + foot;
}

void App::paintPeek(Box b) {
  Peek &p = *peek;
  Box card{b.x + 12, b.y + 44, b.w - 24, p.tall};
  hits.push_back({card, [this] { stopLooking(); }});
  auto files = p.words.empty() ? p.clip.files() : std::vector<Clip::Part>{};
  p.scroll = std::clamp(p.scroll, 0.f, std::max(0.f, p.all - card.h));

  if (p.clip.look == Look::color)
    canvas.round(card, 14, Color::rgb(p.clip.rgb));
  else if (p.pic.w) {
    float k =
        std::min({card.w / float(p.pic.w), card.h / float(p.pic.h),
                  float(p.pic.fullW) / canvas.scale / float(p.pic.w)});  // small ones stay small
    float w = float(p.pic.w) * k, h = float(p.pic.h) * k;
    canvas.pic(p.pic, {card.x + (card.w - w) / 2, card.y + (card.h - h) / 2, w, h}, 14);
  } else
    canvas.round(card, 14, Color::white(.07f));

  canvas.clip(card);
  if (!p.words.empty())
    canvas.text(p.words, {card.x + 12, card.y + 12 - p.scroll, card.w - 24, p.all}, letters, 400,
                Color::white(), left, true);
  for (size_t i = 0; i < files.size(); i++) {
    Box r{card.x + 14, card.y + 8 + rowHeight * float(i) - p.scroll, card.w - 28, rowHeight};
    if (r.bottom() < card.y || r.y > card.bottom()) continue;
    canvas.icon(Icon::file, r.x, r.y + 14, 16, Color::white(.78f));
    float used = canvas.text(amount(files[i].size), r, 12, 400, soft, right);
    canvas.text(files[i].name, {r.x + 27, r.y, r.w - 27 - used - 14, r.h}, 14, 400, Color::white());
  }
  canvas.unclip();

  Box line{b.x + 20, card.bottom(), b.w - 40, foot};
  bool done = p.clip.id == justCopied;
  float wide = canvas.text(done ? "Copied" : "Copy", line, 12, 400, Color::white(), right) + 17;
  Box copy{line.right() - wide, line.y, wide, foot};
  canvas.icon(done ? Icon::check : Icon::enter, copy.x, copy.y + 17, 13, Color::white());
  hits.push_back({copy, [this] { copySelected(); }});
  canvas.text(
      p.detail + " · " + (p.clip.from.empty() ? "This PC" : p.clip.from) + ", " + age(p.clip.date),
      {line.x, line.y, line.w - wide - 14, foot}, 12, 400, soft);
}
