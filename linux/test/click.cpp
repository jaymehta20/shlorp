// Clicks somewhere on a screen of Wayland, where the tests have no mouse. Run: click <x> <y>
// Without a place it is only there, until the screen goes away.
#include "wlr-virtual-pointer.h"
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <linux/input-event-codes.h>
#include <unistd.h>

static zwlr_virtual_pointer_manager_v1 *mice;
int main(int count, char **words) {
  auto *screen = wl_display_connect(nullptr);
  auto *registry = wl_display_get_registry(screen);
  static const wl_registry_listener found{
      [](void *, wl_registry *r, uint32_t name, const char *what, uint32_t) {
        if (!strcmp(what, zwlr_virtual_pointer_manager_v1_interface.name))
          mice = static_cast<zwlr_virtual_pointer_manager_v1 *>(
              wl_registry_bind(r, name, &zwlr_virtual_pointer_manager_v1_interface, 1));
      },
      [](void *, wl_registry *, uint32_t) {}};
  wl_registry_add_listener(registry, &found, nullptr);
  wl_display_roundtrip(screen);
  auto *mouse = zwlr_virtual_pointer_manager_v1_create_virtual_pointer(mice, nullptr);
  if (count < 3)
    while (wl_display_dispatch(screen) >= 0) {}
  if (count < 3) return 0;
  uint32_t time = 0;
  auto done = [&] {
    zwlr_virtual_pointer_v1_frame(mouse);
    wl_display_roundtrip(screen);
    usleep(120'000);
  };
  uint32_t x = uint32_t(atoi(words[1])), y = uint32_t(atoi(words[2]));
  for (uint32_t near : {1, 0}) {
    zwlr_virtual_pointer_v1_motion_absolute(mouse, time += 10, x + near, y, 1440, 900);
    done();
  }
  for (auto state : {WL_POINTER_BUTTON_STATE_PRESSED, WL_POINTER_BUTTON_STATE_RELEASED}) {
    zwlr_virtual_pointer_v1_button(mouse, time += 10, BTN_LEFT, state);
    done();
  }
}
