// The two menus: settings, and what to do with one copy.
#include "app.h"

void App::menu() {
  std::vector<Item> share, out;
  for (auto &d : link.circle.devices) {
    share.push_back({link.isNear(d.id) ? d.name : d.name + " (away)",
                     [this, id = d.id, on = !d.muted] { link.mute(id, on); },
                     !d.muted,
                     {}});
    out.push_back(
        {d.name + ", from all my devices", [this, id = d.id] { link.forget(id); }, {}, {}});
  }
  std::vector<Item> all{
      {"Open at login", [] { setOpensAtLogin(!opensAtLogin()); }, opensAtLogin(), {}},
      {"Clear history", [this] { clear(); }, {}, {}},
      {},
      {"Add a device", [this] { addDevice(); }, {}, {}},
  };
  if (!share.empty()) {
    all.push_back({"Send my copies to", {}, {}, share});
    all.push_back({"Remove", {}, {}, out});
  }
  all.push_back({});
  all.push_back({"Version " SHLORP_VERSION, {}, {}, {}});
  all.push_back({update ? "Restart into " + update->version : "Check for updates",
                 [this] { update ? install() : checkForUpdate(true); },
                 {},
                 {}});
  all.push_back({"Quit Shlorp", quit, {}, {}});
  popUp(all);
}

void App::rowMenu(float x, float y) {
  int h = hitAt(x, y);
  if (face != Face::list || h < 0 || hits[size_t(h)].row < 0) return;
  Clip c = rows[size_t(hits[size_t(h)].row)];
  auto &devices = link.circle.devices;
  selected = c.id;
  std::vector<Item> items;
  std::vector<Bytes> all;
  if (Bytes what = offer(c); !what.empty() && what != "Send")
    items.push_back({what, [this, c] { takeOffer(c); }, {}, {}});
  items.push_back({"Look closer",
                   [this, id = c.id] {
                     selected = id;
                     look();
                   },
                   {},
                   {}});
  for (auto &d : devices) {
    items.push_back({"Send to " + d.name, [this, c, id = d.id] { sendTo(c, {id}); }, {}, {}});
    all.push_back(d.id);
  }
  if (all.size() > 1)
    items.push_back({"Send to all devices", [this, c, all] { sendTo(c, all); }, {}, {}});
  items.push_back({});
  items.push_back({"Delete", [this, id = c.id] { remove(id); }, {}, {}});
  popUp(items);
}
