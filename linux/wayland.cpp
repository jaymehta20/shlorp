// The clipboard of Wayland. An app without the keyboard may only see it through "data control",
// which KDE, Hyprland, Sway and others have, and GNOME does not.
#include "linux.h"
#include "ext-data-control-v1.h"
#include <fcntl.h>
#include <gdk/gdkwayland.h>
#include <unistd.h>
#include <utility>

using DataManager = ext_data_control_manager_v1;
using DataDevice = ext_data_control_device_v1;
using DataOffer = ext_data_control_offer_v1;
using DataSource = ext_data_control_source_v1;

struct Wayland : Clipboard {
  Board &board;
  DataManager *manager = nullptr;
  DataDevice *device = nullptr;
  std::map<DataOffer *, Types> offers;  // all that still exist
  DataOffer *now = nullptr;
  int reading = -1;
  bool first = true;

  explicit Wayland(Board &b) : board(b) {}

  /// The older protocol of wlroots is the same one under another name. KDE dropped it in
  /// Plasma 6.5, and not everyone else has the new one.
  bool find(wl_registry *registry, const char *interface, uint32_t name) {
    static const wl_interface older = [] {
      wl_interface i = ext_data_control_manager_v1_interface;
      i.name = "zwlr_data_control_manager_v1";
      return i;
    }();
    for (auto *known : {&ext_data_control_manager_v1_interface, &older}) {
      if (strcmp(interface, known->name)) continue;
#ifdef DEBUG
      if (known != &older && getenv("SHLORP_OLDER")) continue;
#endif
      if (!manager)
        manager = static_cast<DataManager *>(wl_registry_bind(registry, name, known, 1));
      return true;
    }
    return false;
  }
  bool start() {
    GdkDisplay *d = gdk_display_get_default();
    auto *display = gdk_wayland_display_get_wl_display(d);
    static const wl_registry_listener found{
        [](void *me, wl_registry *r, uint32_t name, const char *interface, uint32_t) {
          static_cast<Wayland *>(me)->find(r, interface, name);
        },
        [](void *, wl_registry *, uint32_t) {}};
    wl_registry *registry = wl_display_get_registry(display);
    wl_registry_add_listener(registry, &found, this);
    wl_display_roundtrip(display);
    if (!manager) return false;
    listen();
    return true;
  }
  void listen() {
    GdkSeat *seat = gdk_display_get_default_seat(gdk_display_get_default());
    if (!seat) return after(1000, [this] { listen(); });
    first = true;
    device =
        ext_data_control_manager_v1_get_data_device(manager, gdk_wayland_seat_get_wl_seat(seat));
    static const ext_data_control_device_v1_listener events{
        [](void *me, DataDevice *, DataOffer *o) { static_cast<Wayland *>(me)->appears(o); },
        [](void *me, DataDevice *, DataOffer *o) { static_cast<Wayland *>(me)->selected(o); },
        [](void *me, DataDevice *d) {
          auto *w = static_cast<Wayland *>(me);
          ext_data_control_device_v1_destroy(d);
          w->device = nullptr;
          w->drop(std::exchange(w->now, nullptr));
          after(1000, [w] { w->listen(); });
        },
        [](void *me, DataDevice *, DataOffer *o) { static_cast<Wayland *>(me)->drop(o); }};
    ext_data_control_device_v1_add_listener(device, &events, this);
  }

  // ---- somebody copied
  void appears(DataOffer *o) {
    static const ext_data_control_offer_v1_listener types{
        [](void *me, DataOffer *o, const char *type) {
          static_cast<Wayland *>(me)->offers[o].push_back(type);
        }};
    offers[o];
    ext_data_control_offer_v1_add_listener(o, &types, this);
  }
  void drop(DataOffer *o) {
    if (o && offers.erase(o)) ext_data_control_offer_v1_destroy(o);
  }
  void selected(DataOffer *o) {
    if (o != now) drop(now);
    now = o;
    if (std::exchange(first, false) || !o) return;  // what was there before we came is not a copy
    board.offered(offers[o]);
  }
  void stopReading() {
    if (reading < 0) return;
    forgetFile(reading);
    close(std::exchange(reading, -1));
  }
  void fetch(const Bytes &type, std::function<void(Bytes)> act) override {
    stopReading();
    int ends[2];
    if (!now || pipe2(ends, O_CLOEXEC)) return;
    ext_data_control_offer_v1_receive(now, type.c_str(), ends[1]);
    wl_display_flush(gdk_wayland_display_get_wl_display(gdk_display_get_default()));
    close(ends[1]);
    reading = ends[0];
    fcntl(reading, F_SETFL, O_NONBLOCK);
    auto all = std::make_shared<Bytes>();
    whenReadable(reading, [this, all, act = std::move(act)] {
      static char part[64 << 10];
      ssize_t n = read(reading, part, sizeof part);
      if (n < 0 && (errno == EAGAIN || errno == EINTR)) return;
      if (n > 0) all->append(part, size_t(n));
      if (n > 0 && all->size() <= maxClip) return;
      auto done = act;  // this one goes away with the file
      Bytes b = std::move(*all);
      stopReading();
      if (n >= 0) done(std::move(b));
    });
  }

  // ---- somebody pastes
  bool offer(const Types &types) override {
    if (!device) return false;
    DataSource *s = ext_data_control_manager_v1_create_data_source(manager);
    static const ext_data_control_source_v1_listener events{
        [](void *me, DataSource *, const char *type, int file) {
          // whoever pastes reads as slowly as they like
          background([file, work = static_cast<Wayland *>(me)->board.paste(
                                type, [file](const Bytes &b) { writeAll(file, b); })]() -> Do {
            fcntl(file, F_SETFL, fcntl(file, F_GETFL) & ~O_NONBLOCK);  // or a big one is cut
            work();
            close(file);
            return [] {};
          });
        },
        [](void *, DataSource *s) { ext_data_control_source_v1_destroy(s); }};
    ext_data_control_source_v1_add_listener(s, &events, this);
    for (auto &t : types)
      ext_data_control_source_v1_offer(s, t.c_str());
    ext_data_control_device_v1_set_selection(device, s);
    wl_display_flush(gdk_wayland_display_get_wl_display(gdk_display_get_default()));
    return true;
  }
};
std::unique_ptr<Clipboard> wayland(Board &b) {
  auto w = std::make_unique<Wayland>(b);
  if (!w->start()) return nullptr;
  return w;
}
