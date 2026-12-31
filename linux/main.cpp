// Where it starts, and what the desktop tells us.
#include "linux.h"
#include <clocale>
#include <csignal>
#include <gdk/gdkwayland.h>
#include <gtk-layer-shell.h>
#include <gtk/gtk.h>
#include <sys/signalfd.h>
#include <unistd.h>

const char *const networkHint =
    "Stay on the same Wi-Fi. A firewall on this computer can also be in the way.";

// shortcut: no updates yet, they come with the packages
void App::checkForUpdate(bool) {}
void App::install() {}

static bool testing() {
#ifdef DEBUG
  return getenv("SHLORP_TEST");
#else
  return false;
#endif
}
static Bytes computerName() {
#ifdef DEBUG
  if (const char *name = getenv("SHLORP_NAME")) return name;
#endif
  char name[256] = "";
  gethostname(name, sizeof name - 1);
  return *name ? name : "Linux";
}

static void everyTenMinutes() {  // rarely: every ping wakes the phone
  after(600'000, [] {
    app->link.check();
    everyTenMinutes();
  });
}

// ---- open at login
static Bytes startsHere() {
  return placeFor("XDG_CONFIG_HOME", ".config", "autostart/shlorp.desktop");
}
bool opensAtLogin() {
  return !access(startsHere().c_str(), F_OK);
}
void setOpensAtLogin(bool on) {
  Bytes file = startsHere();
  if (!on) {
    unlink(file.c_str());
    return;
  }
  makeFolders(file.substr(0, file.rfind('/')));
  Bytes exec;
  for (char c : itself()) {
    if (strchr("\"`$\\", c)) exec += "\\\\";
    exec += c;
    if (c == '%') exec += c;
  }
  Bytes text = "[Desktop Entry]\nType=Application\nName=Shlorp\nExec=\"" + exec + "\" --quiet\n";
  g_file_set_contents(file.c_str(), text.c_str(), gssize(text.size()), nullptr);
}

/// Only one runs. Starting it again opens the list, so any desktop can have a shortcut for it.
static bool handOver(bool quiet) {
  auto *one = g_application_new("app.shlorp", G_APPLICATION_DEFAULT_FLAGS);
  g_signal_connect(one, "activate", G_CALLBACK(+[] { app->toggle(); }), nullptr);
  if (!g_application_register(one, nullptr, nullptr) || !g_application_get_is_remote(one))
    return false;
  if (!quiet) g_application_activate(one);
  g_dbus_connection_flush_sync(g_application_get_dbus_connection(one), nullptr, nullptr);
  return true;
}
static void noticeWakingUp() {
  auto *bus = g_bus_get_sync(G_BUS_TYPE_SYSTEM, nullptr, nullptr);
  if (!bus) return;
  g_dbus_connection_signal_subscribe(
      bus, "org.freedesktop.login1", "org.freedesktop.login1.Manager", "PrepareForSleep",
      "/org/freedesktop/login1", nullptr, G_DBUS_SIGNAL_FLAGS_NONE,
      [](GDBusConnection *, const char *, const char *, const char *, const char *, GVariant *v,
         void *) {
        gboolean sleeps = TRUE;
        g_variant_get(v, "(b)", &sleeps);
        if (!sleeps) app->link.check();
      },
      nullptr, nullptr);
}

int main(int count, char **words) {
  bool quiet = false;
  for (int i = 1; i < count; i++)
    quiet |= !strcmp(words[i], "--quiet");
  signal(SIGPIPE, SIG_IGN);  // a device that hangs up shows at the next write
  sigset_t goodbyes, before;
  sigemptyset(&goodbyes);
  for (int s : {SIGINT, SIGTERM, SIGHUP})
    sigaddset(&goodbyes, s);
  sigprocmask(SIG_BLOCK, &goodbyes, &before);  // before any thread starts, which gets the same

  g_set_prgname("app.shlorp");
  g_set_application_name("Shlorp");
  if (!gtk_init_check(&count, &words)) {
    fprintf(stderr, "Shlorp needs a desktop: there is no screen here.\n");
    return 1;
  }
  setlocale(LC_CTYPE, "C.UTF-8");  // copies are UTF-8, whatever the terminal says
  bool onWayland = GDK_IS_WAYLAND_DISPLAY(gdk_display_get_default());
  if (onWayland && !gtk_layer_is_supported() && !getenv("GDK_BACKEND")) {
    // GNOME: only an X11 window can say where it wants to be
    setenv("GDK_BACKEND", "x11", 1);
    sigprocmask(SIG_SETMASK, &before, nullptr);
    execv(itself().c_str(), words);
  }
  if (!testing() && handOver(quiet)) return 0;

  whenReadable(signalfd(-1, &goodbyes, SFD_CLOEXEC), quit);
  static App it(load(), computerName());
  app = &it;
  makeWindow();
  app->board.start();
  app->browseAgain();
  app->link.start();
  everyTenMinutes();
  noticeWakingUp();
  if (!testing() || getenv("SHLORP_KEYS")) takeShortcut();
#ifdef DEBUG
  if (testing()) remoteControl();
#endif
  if (app->link.circle.devices.empty())
    app->link.startPairing();
  else if (!testing() && !quiet)
    app->openUp(false);
  loop(drawIfNeeded);
  app->link.stop();
  goodbye();
  app->board.tidy({});
}
