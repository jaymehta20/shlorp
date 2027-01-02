// Our window: a clear one at the top of the screen that never changes its size. Only the black
// shape in it can be clicked, everything around it belongs to the apps below.
#include "linux.h"
#include <algorithm>
#include <atk/atk.h>
#include <cmath>
#include <gdk/gdkkeysyms.h>
#include <gdk/gdkwayland.h>
#include <gdk/gdkx.h>
#include <gtk-layer-shell.h>
#include <gtk/gtk.h>
#include <utility>

// the biggest shape, with its bounce and its shadow
static constexpr float wide = 560, tall = windowTall;
static GtkWidget *window;
static GtkIMContext *letters;            // what is typed, in any language
static std::vector<GtkWidget *> around;  // Wayland: these get the clicks next to the list
static bool surrounded;                  // they are on screen; hidden ones are kept
static bool onWayland, focused, ticking;
// GNOME: we are an X11 app there, but only a real window gets the keyboard, and never over the
// panel
static bool onGnome;
static float text = 1;  // bigger when someone asked the desktop for bigger letters
static int64_t lastFrame, frameAsked;
static int openings;  // of the list, with the keyboard
static Box body;      // in the window, both without the size of the letters
static std::pair<float, float> mouse;
static std::pair<int, int> icon;  // where the one next to the clock was clicked
static bool low;                  // it is at the bottom, so the list opens above it
static float lift;                // where the picture starts in the window, and how clear it is
static float opacity = 1;
static constexpr float gap = 10, side = 34;  // to the panel, and the room for the shadow

static float screenScale() {
  if (!onWayland || gtk_widget_get_mapped(window))
    return float(gtk_widget_get_scale_factor(window));
  // it is not known yet where it opens. Too sharp for one moment is better than too blurry
  int most = 1;
  GdkDisplay *d = gdk_display_get_default();
  for (int i = 0; i < gdk_display_get_n_monitors(d); i++)
    most = std::max(most, gdk_monitor_get_scale_factor(gdk_display_get_monitor(d, i)));
  return float(most);
}
/// The window is next to the panel, the list `gap` from it, and its shadow may fall on the panel.
static void nextToIcon(GdkDisplay *d, int w, int h) {
  auto [x, y] = icon;
  if (!onWayland) {  // these are real pixels there
    x /= gtk_widget_get_scale_factor(window);
    y /= gtk_widget_get_scale_factor(window);
  }
  GdkMonitor *m = gdk_display_get_monitor_at_point(d, x, y);
  GdkRectangle all, r;
  gdk_monitor_get_geometry(m, &all);
  gdk_monitor_get_workarea(m, &r);
  low = y > all.y + all.height / 2;
  int half = int((Peek::width / 2 + gap) * text), over = int((side - gap) * text);
  x = std::clamp(x, r.x + half, std::max(r.x + half, r.x + r.width - half)) - w / 2;
  if (!onWayland)
    return gtk_window_move(GTK_WINDOW(window), x, low ? r.y + r.height + over - h : r.y - over);
  auto *l = GTK_WINDOW(window);
  if (gtk_layer_get_monitor(l) != m) gtk_layer_set_monitor(l, m);
  gtk_layer_set_anchor(l, GTK_LAYER_SHELL_EDGE_TOP, !low);
  gtk_layer_set_anchor(l, GTK_LAYER_SHELL_EDGE_BOTTOM, low);
  gtk_layer_set_anchor(l, GTK_LAYER_SHELL_EDGE_LEFT, TRUE);
  gtk_layer_set_margin(l, low ? GTK_LAYER_SHELL_EDGE_BOTTOM : GTK_LAYER_SHELL_EDGE_TOP, -over);
  gtk_layer_set_margin(l, GTK_LAYER_SHELL_EDGE_LEFT, x - all.x);
  gtk_layer_set_exclusive_zone(l, 0);
}
/// On the screen that is in use, from its edge and also over a panel.
static void hangFromTop() {
  auto *l = GTK_WINDOW(window);
  if (gtk_layer_get_monitor(l)) gtk_layer_set_monitor(l, nullptr);
  gtk_layer_set_anchor(l, GTK_LAYER_SHELL_EDGE_TOP, TRUE);
  for (auto edge : {GTK_LAYER_SHELL_EDGE_BOTTOM, GTK_LAYER_SHELL_EDGE_LEFT})
    gtk_layer_set_anchor(l, edge, FALSE);
  gtk_layer_set_margin(l, GTK_LAYER_SHELL_EDGE_TOP, 0);
  gtk_layer_set_exclusive_zone(l, -1);
}
void chooseScreen(App &a) {
  // it can still be fading away. GTK forgets the next place of a window that moved while it was
  // open
  if (gtk_widget_get_mapped(window)) gtk_widget_hide(window);
  text = std::clamp(float(gdk_screen_get_resolution(gdk_screen_get_default())) / 96, 1.f, 3.f);
  a.canvas.scale = screenScale() * text;
  int w = int(wide * text);
  // a layer of Wayland without a size that it asks for is never drawn
  gtk_widget_set_size_request(window, w, int(tall * text));
  GdkDisplay *d = gdk_display_get_default();
  if (a.under) return nextToIcon(d, w, int(tall * text));
  if (onWayland) return hangFromTop();
  int x = 0, y = 0;
  GdkRectangle r;
  gdk_device_get_position(gdk_seat_get_pointer(gdk_display_get_default_seat(d)), nullptr, &x, &y);
  auto place = onGnome ? gdk_monitor_get_workarea : gdk_monitor_get_geometry;
  place(gdk_display_get_monitor_at_point(d, x, y), &r);
  gtk_window_move(GTK_WINDOW(window), r.x + (r.width - w) / 2, r.y);
}

// ---- drawing
static void paintInto(cairo_t *c, cairo_surface_t *picture) {
  float s = app->canvas.scale / text;
  double left = (wide * text - cairo_image_surface_get_width(picture) / s) / 2;
  cairo_save(c);
  cairo_translate(c, std::round(left), std::round(lift * text));
  cairo_scale(c, 1 / s, 1 / s);
  cairo_set_source_surface(c, picture, 0, 0);
  cairo_paint_with_alpha(c, opacity);
  cairo_restore(c);
  cairo_scale(c, text, text);
  drawMenu(c);
}
static gboolean draw(GtkWidget *, cairo_t *c, void *) {
  cairo_set_operator(c, CAIRO_OPERATOR_SOURCE);
  cairo_set_source_rgba(c, 0, 0, 0, 0);
  cairo_paint(c);
  cairo_set_operator(c, CAIRO_OPERATOR_OVER);
  if (auto *picture = drawn(app->canvas)) paintInto(c, picture);
  return TRUE;
}
/// Without a compositor nothing can be see-through: then the window itself gets the shape.
static void cutOut(GdkWindow *w) {
  if (gdk_screen_is_composited(gdk_screen_get_default()))
    return gdk_window_shape_combine_region(w, nullptr, 0, 0);
  auto *bits = cairo_image_surface_create(CAIRO_FORMAT_A8, int(wide * text), int(tall * text));
  cairo_t *c = cairo_create(bits);
  paintInto(c, drawn(app->canvas));
  cairo_destroy(c);
  auto *shape = gdk_cairo_region_create_from_surface(bits);
  gdk_window_shape_combine_region(w, shape, 0, 0);
  cairo_region_destroy(shape);
  cairo_surface_destroy(bits);
}
void present(App &, const Spot &spot) {
  lastFrame = steadyMs();
  bool under = spot.shapeTop > 0;
  opacity = spot.opacity;
  lift = !under ? 0
         : low  ? tall - side - spot.shapeTop - spot.shapeHeight + spot.slide
                : -spot.slide;
  body = {(wide - spot.shapeWidth) / 2, spot.shapeTop + lift, spot.shapeWidth, spot.shapeHeight};
  GdkWindow *w = gtk_widget_get_window(window);
  auto *shape = cairo_region_create();
  for (Box b : {body, menuPlace()}) {
    cairo_rectangle_int_t r{int(b.x * text), int(b.y * text), int(b.w * text), int(b.h * text)};
    cairo_region_union_rectangle(shape, &r);
  }
  gdk_window_input_shape_combine_region(w, shape, 0, 0);
  cairo_region_destroy(shape);
  if (!onWayland) cutOut(w);
  gtk_widget_queue_draw(window);
}
/// Every frame on the clock of the screen, which only runs while there is something to draw.
int64_t drawIfNeeded() {
  if (!app->moving && (app->face == Face::idle || !app->dirty)) return -1;
  if (!ticking) {
    ticking = true;
    frameAsked = steadyMs();
    gtk_widget_add_tick_callback(
        window,
        [](GtkWidget *, GdkFrameClock *, void *) -> gboolean {
          if (app->moving || app->dirty) app->frame();
          ticking = app->moving;
          return ticking;
        },
        nullptr, nullptr);
  }
  // a screen that is off has no frames, and the movement still has to end
  if (steadyMs() - std::max(lastFrame, frameAsked) > 100) app->frame();
  return 100;
}

// ---- opening and closing
static bool wantsKeys() {
  return app->face == Face::list;
}
static void leave() {
  app->lostFocus = steadyMs();
  app->close();
}
/// X11 gives the keyboard, and the clicks next to the list, to who asks first.
static void grab(int tries = 25) {
  if (!wantsKeys()) return;
  GdkSeat *seat = gdk_display_get_default_seat(gdk_display_get_default());
  if (gdk_seat_grab(seat, gtk_widget_get_window(window), GDK_SEAT_CAPABILITY_ALL, TRUE, nullptr,
                    nullptr, nullptr, nullptr) == GDK_GRAB_SUCCESS)
    return;
  if (tries)
    after(20, [tries] { grab(tries - 1); });
  else
    app->close();  // without the keyboard there would be no way out
}
/// What makes a window of GNOME look like none: no frame, not in the dock, above the others.
static void bare(GtkWindow *w) {
  gtk_window_set_type_hint(w, GDK_WINDOW_TYPE_HINT_UTILITY);
  gtk_window_set_decorated(w, FALSE);
  gtk_window_set_skip_taskbar_hint(w, TRUE);
  gtk_window_set_skip_pager_hint(w, TRUE);
  gtk_window_set_keep_above(w, TRUE);
  gtk_window_stick(w);
}
/// Clear windows next to the list, because Wayland says nothing about a click elsewhere.
static void makeAround() {
  GdkDisplay *d = gdk_display_get_default();
  for (int i = 0; i < gdk_display_get_n_monitors(d); i++) {
    GtkWidget *w = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_widget_set_app_paintable(w, TRUE);
    gtk_widget_set_visual(w, gdk_screen_get_rgba_visual(gdk_screen_get_default()));
    if (onGnome) {
      bare(GTK_WINDOW(w));
      gtk_window_set_accept_focus(GTK_WINDOW(w), FALSE);
    } else {
      gtk_layer_init_for_window(GTK_WINDOW(w));
      gtk_layer_set_namespace(GTK_WINDOW(w), "shlorp-around");
      gtk_layer_set_layer(GTK_WINDOW(w), GTK_LAYER_SHELL_LAYER_TOP);  // the list is one higher
      gtk_layer_set_monitor(GTK_WINDOW(w), gdk_display_get_monitor(d, i));
      gtk_layer_set_exclusive_zone(GTK_WINDOW(w), -1);
      for (auto edge : {GTK_LAYER_SHELL_EDGE_LEFT, GTK_LAYER_SHELL_EDGE_RIGHT,
                        GTK_LAYER_SHELL_EDGE_TOP, GTK_LAYER_SHELL_EDGE_BOTTOM})
        gtk_layer_set_anchor(GTK_WINDOW(w), edge, TRUE);
      gtk_widget_set_size_request(w, 1, 1);
    }
    gtk_widget_add_events(w, GDK_BUTTON_PRESS_MASK | GDK_BUTTON_RELEASE_MASK);
    // on the way up: GTK waits for that, and hears nothing else when the window is gone by then
    g_signal_connect(w, "button-release-event", G_CALLBACK(+[]() -> gboolean {
                       leave();
                       return TRUE;
                     }),
                     nullptr);
    around.push_back(w);
  }
}
static void surround() {
  if (around.empty()) makeAround();
  GdkDisplay *d = gdk_display_get_default();
  for (size_t i = 0; i < around.size(); i++) {
    if (onGnome) {
      GdkRectangle r;
      gdk_monitor_get_workarea(gdk_display_get_monitor(d, int(i)), &r);
      gtk_window_move(GTK_WINDOW(around[i]), r.x, r.y);
      gtk_widget_set_size_request(around[i], r.width, r.height);
    }
    gtk_widget_show(around[i]);
  }
  surrounded = true;
}
static void openAround() {
  if (!std::exchange(surrounded, false)) return;
  post([] {  // not while it is telling us about a click
    if (!surrounded)
      for (auto *w : around)
        gtk_widget_hide(w);
  });
}
/// A screen came or went: they are made again for the ones there are.
static void newScreens() {
  for (auto *w : std::exchange(around, {}))
    gtk_widget_destroy(w);
  if (std::exchange(surrounded, false)) surround();
}
void showWindow(bool focus) {
  closeMenu();
  if (!wantsKeys())
    openAround();
  else if ((onWayland || onGnome) && !surrounded)
    surround();
  if (onWayland) {
    // with a number to compare, Esc works after a click; news never takes the keyboard
    gtk_layer_set_keyboard_mode(GTK_WINDOW(window),
                                wantsKeys() ? GTK_LAYER_SHELL_KEYBOARD_MODE_EXCLUSIVE
                                : app->face == Face::looking || app->face == Face::code
                                    ? GTK_LAYER_SHELL_KEYBOARD_MODE_ON_DEMAND
                                    : GTK_LAYER_SHELL_KEYBOARD_MODE_NONE);
  } else if (onGnome) {
    gtk_window_set_accept_focus(GTK_WINDOW(window), wantsKeys());
  } else if (!wantsKeys())
    gdk_seat_ungrab(gdk_display_get_default_seat(gdk_display_get_default()));
  gtk_widget_show(window);
  if (!focus) return;
  openings++;
  gtk_im_context_reset(letters);
  gtk_im_context_focus_in(letters);
  if (onGnome) {
    GdkWindow *w = gtk_widget_get_window(window);
    gtk_window_present_with_time(GTK_WINDOW(window), gdk_x11_get_server_time(w));
  } else if (!onWayland) {
    gdk_window_raise(gtk_widget_get_window(window));
    grab();
  }
}
void hideWindow() {
  closeMenu();
  openAround();
  gtk_im_context_focus_out(letters);
  if (!onWayland && !onGnome)
    gdk_seat_ungrab(gdk_display_get_default_seat(gdk_display_get_default()));
  gtk_widget_hide(window);
  focused = false;
}

// ---- the icon next to the clock
void openAt(int x, int y) {
  icon = {x, y};
  app->trayClicked();
}

// ---- mouse and keys
Box shapePlace() {
  return body;
}
std::pair<float, float> mousePlace() {
  return mouse;
}
static std::pair<float, float> at(double x, double y) {
  auto *picture = drawn(app->canvas);
  if (!picture) return {-1, -1};
  float w = float(cairo_image_surface_get_width(picture)) / app->canvas.scale;
  return {float(x) / text - (wide - w) / 2, float(y) / text - lift};
}
static gboolean moved(GtkWidget *, GdkEventMotion *e, void *) {
  static double lastX = -1, lastY = -1;
  bool really = e->x_root != lastX || e->y_root != lastY;
  lastX = e->x_root;
  lastY = e->y_root;
  mouse = {float(e->x) / text, float(e->y) / text};
  if (menuIsOpen()) {
    if (really) menuMoved(mouse.first, mouse.second);
    return TRUE;
  }
  auto [x, y] = at(e->x, e->y);
  app->mouseMoved(x, y, really);
  return TRUE;
}
static gboolean pressed(GtkWidget *, GdkEventButton *e, void *) {
  if (e->type != GDK_BUTTON_PRESS) return TRUE;  // the second of two quick ones came already
  mouse = {float(e->x) / text, float(e->y) / text};
  if (menuIsOpen()) {
    menuPressed(mouse.first, mouse.second);
    return TRUE;
  }
  if (!body.has(mouse.first, mouse.second)) {
    if (wantsKeys()) leave();
    return TRUE;
  }
  auto [x, y] = at(e->x, e->y);
  if (e->button == 1) app->mouseDown(x, y);
  if (e->button == 3) app->rowMenu(x, y);
  return TRUE;
}
static gboolean released(GtkWidget *, GdkEventButton *e, void *) {
  if (menuIsOpen()) {
    if (e->button == 1) menuReleased(float(e->x) / text, float(e->y) / text);
    return TRUE;
  }
  auto [x, y] = at(e->x, e->y);
  if (e->button == 1) app->mouseUp(x, y);
  return TRUE;
}
static float toGo;  // of a notch of the wheel
static void glide() {
  if (app->face != Face::list) toGo = 0;
  float step = std::abs(toGo) < 2 ? toGo : toGo * .35f;
  toGo -= step;
  app->scrollBy(step);
  if (toGo) after(15, glide);
}
static gboolean scrolled(GtkWidget *, GdkEventScroll *e, void *) {
  double by = e->direction == GDK_SCROLL_UP ? -1 : e->direction == GDK_SCROLL_DOWN ? 1 : 0;
  if (e->direction == GDK_SCROLL_SMOOTH) by = e->delta_y;
  GdkDevice *from = gdk_event_get_source_device(reinterpret_cast<GdkEvent *>(e));
  bool fingers = from && gdk_device_get_source(from) == GDK_SOURCE_TOUCHPAD;
  if (menuIsOpen()) return TRUE;
  float points = float(by) * (fingers ? 15 : 88);
  // a touchpad sends many small ones, which are smooth as they are
  if (fingers || std::abs(by) < 1 || wantsNoMotion()) {
    app->scrollBy(points);
    return TRUE;
  }
  bool still = !toGo;
  toGo += points;
  if (still) glide();
  return TRUE;
}
/// The key as it is on a keyboard with Latin letters, for shortcuts.
static guint latin(const GdkEventKey *e) {
  guint key = e->keyval;
  GdkKeymap *map = gdk_keymap_get_for_display(gdk_display_get_default());
  if (!g_ascii_isprint(int(std::min(key, 255u))) || key > 127)
    gdk_keymap_translate_keyboard_state(map, e->hardware_keycode, GdkModifierType(0), 0, &key,
                                        nullptr, nullptr, nullptr);
  return gdk_keyval_to_lower(key);
}
static guint down;  // the key that is held
static gboolean keyPressed(GtkWidget *, GdkEventKey *e, void *) {
  auto press = [](Press k) -> gboolean {
    if (!menuIsOpen()) return app->key(k);
    menuKey(k);
    return TRUE;
  };
  // a Space that is still down would open and close it all the time
  bool again = std::exchange(down, e->keyval) == e->keyval;
  if (again && e->keyval == GDK_KEY_space && app->peek) return TRUE;
  if (wantsKeys() && !menuIsOpen() && gtk_im_context_filter_keypress(letters, e)) return TRUE;
  bool ctrl = e->state & GDK_CONTROL_MASK;
  switch (e->keyval) {
    case GDK_KEY_Escape:
      return press(Press::esc);
    case GDK_KEY_Down:
    case GDK_KEY_KP_Down:
      return press(Press::down);
    case GDK_KEY_Up:
    case GDK_KEY_KP_Up:
      return press(Press::up);
    case GDK_KEY_Page_Down:
    case GDK_KEY_KP_Page_Down:
      return press(Press::pageDown);
    case GDK_KEY_Page_Up:
    case GDK_KEY_KP_Page_Up:
      return press(Press::pageUp);
    case GDK_KEY_Return:
    case GDK_KEY_KP_Enter:
    case GDK_KEY_ISO_Enter:
      return press(ctrl ? Press::offer : Press::enter);
    case GDK_KEY_Delete:
    case GDK_KEY_KP_Delete:
      return press(Press::remove);
    case GDK_KEY_BackSpace:
      return press(ctrl ? Press::backWord : Press::back);
  }
  if (menuIsOpen()) return TRUE;
  if (ctrl && latin(e) == GDK_KEY_a) return app->key(Press::clear);
  if (ctrl && latin(e) == GDK_KEY_v)
    gtk_clipboard_request_text(
        gtk_clipboard_get(GDK_SELECTION_CLIPBOARD),
        [](GtkClipboard *, const char *t, void *) {
          if (t) app->typed(t);
        },
        nullptr);
  return TRUE;
}

// ---- what the desktop knows
bool wantsNoMotion() {
  gboolean on = TRUE;
  g_object_get(gtk_settings_get_default(), "gtk-enable-animations", &on, nullptr);
  return !on;
}
void speak(const Bytes &words) {
  AtkObject *a = gtk_widget_get_accessible(window);
  if (a && g_signal_lookup("announcement", ATK_TYPE_OBJECT))
    g_signal_emit_by_name(a, "announcement", words.c_str());
}

// ---- Super Alt V, or Ctrl Alt V when that is taken
static GdkFilterReturn hotkey(GdkXEvent *x, GdkEvent *, void *) {
  auto *e = static_cast<XEvent *>(x);
  static int code = XKeysymToKeycode(e->xany.display, XK_v);
  if (e->type != KeyPress || int(e->xkey.keycode) != code) return GDK_FILTER_CONTINUE;
  if (!(e->xkey.state & Mod1Mask) || !(e->xkey.state & (Mod4Mask | ControlMask)))
    return GDK_FILTER_CONTINUE;
  app->toggle();
  return GDK_FILTER_REMOVE;
}
static const char *shortcut = nullptr;
Bytes howToOpen() {
  if (onWayland || onGnome || !shortcut) return "The husky by the clock has all your copies";
  return Bytes(shortcut) + " Alt V shows all you copied";
}
/// Wayland has no such thing: there the desktop starts Shlorp again, and that opens the list.
void takeShortcut() {
  if (onWayland) return;
  GdkDisplay *d = gdk_display_get_default();
  auto *x = gdk_x11_display_get_xdisplay(d);
  GdkWindow *root = gdk_get_default_root_window();
  for (unsigned with : {Mod4Mask, ControlMask}) {
    gdk_x11_display_error_trap_push(d);
    for (unsigned lock : {0, LockMask, Mod2Mask, LockMask | Mod2Mask})  // Caps Lock and Num Lock
      XGrabKey(x, XKeysymToKeycode(x, XK_v), with | Mod1Mask | lock,
               gdk_x11_get_default_root_xwindow(), False, GrabModeAsync, GrabModeAsync);
    if (gdk_x11_display_error_trap_pop(d)) continue;
    shortcut = with == Mod4Mask ? "Super" : "Ctrl";
    break;
  }
  gdk_window_add_filter(root, hotkey, nullptr);
}

void makeWindow() {
  onWayland = GDK_IS_WAYLAND_DISPLAY(gdk_display_get_default());
  onGnome = !onWayland && getenv("WAYLAND_DISPLAY");
  window = gtk_window_new(onWayland || onGnome ? GTK_WINDOW_TOPLEVEL : GTK_WINDOW_POPUP);
  gtk_window_set_title(GTK_WINDOW(window), "Shlorp");
  gtk_window_set_type_hint(GTK_WINDOW(window), GDK_WINDOW_TYPE_HINT_NOTIFICATION);
  gtk_widget_set_app_paintable(window, TRUE);
  if (auto *clear = gdk_screen_get_rgba_visual(gdk_screen_get_default()))
    gtk_widget_set_visual(window, clear);
  gtk_window_set_resizable(GTK_WINDOW(window), FALSE);
  if (onGnome) bare(GTK_WINDOW(window));
  if (onWayland) {
    gtk_layer_init_for_window(GTK_WINDOW(window));
    gtk_layer_set_namespace(GTK_WINDOW(window), "shlorp");
    gtk_layer_set_layer(GTK_WINDOW(window), GTK_LAYER_SHELL_LAYER_OVERLAY);
    hangFromTop();
  }
  gtk_widget_add_events(window, GDK_POINTER_MOTION_MASK | GDK_BUTTON_PRESS_MASK |
                                    GDK_BUTTON_RELEASE_MASK | GDK_LEAVE_NOTIFY_MASK |
                                    GDK_SCROLL_MASK | GDK_SMOOTH_SCROLL_MASK | GDK_KEY_PRESS_MASK |
                                    GDK_KEY_RELEASE_MASK);
  auto on = [](const char *what, GCallback act) { g_signal_connect(window, what, act, nullptr); };
  on("draw", G_CALLBACK(draw));
  on("motion-notify-event", G_CALLBACK(moved));
  on("button-press-event", G_CALLBACK(pressed));
  on("button-release-event", G_CALLBACK(released));
  on("scroll-event", G_CALLBACK(scrolled));
  on("key-press-event", G_CALLBACK(keyPressed));
  on("key-release-event", G_CALLBACK(+[]() -> gboolean {
       down = 0;
       return FALSE;
     }));
  on("leave-notify-event", G_CALLBACK(+[]() -> gboolean {
       app->mouseLeft();
       return TRUE;
     }));
  on("focus-in-event", G_CALLBACK(+[]() -> gboolean {
       focused = true;
       return FALSE;
     }));
  on("focus-out-event", G_CALLBACK(+[]() -> gboolean {
       focused = false;
       if (!wantsKeys()) return FALSE;   // we gave it up ourselves
       after(60, [opening = openings] {  // sometimes it goes away and comes back at once
         // not the list that lost it when it was closed and opened again since
         if (opening == openings && !focused && (onWayland || onGnome) && wantsKeys()) leave();
       });
       return FALSE;
     }));
  on("delete-event", G_CALLBACK(+[]() -> gboolean { return TRUE; }));
  on("notify::scale-factor", G_CALLBACK(+[] {
       app->canvas.scale = screenScale() * text;
       app->dirty = true;
     }));
  for (auto *screens : {"monitor-added", "monitor-removed"})
    g_signal_connect(gdk_display_get_default(), screens, G_CALLBACK(newScreens), nullptr);
  gtk_widget_realize(window);
  letters = gtk_im_multicontext_new();
  gtk_im_context_set_client_window(letters, gtk_widget_get_window(window));
  GdkRectangle field{125, 44, 330, 40};  // where the words are that an input method completes
  gtk_im_context_set_cursor_location(letters, &field);
  g_signal_connect(letters, "commit",
                   G_CALLBACK(+[](GtkIMContext *, const char *t, void *) { app->typed(t); }),
                   nullptr);
}
