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
    "Stay on the same Wi-Fi. A firewall or VPN on this computer can be in the way.";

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
    app->checkForUpdate();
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
  for (char c : startedAs()) {
    if (strchr("\"`$\\", c)) exec += "\\\\";
    exec += c;
    if (c == '%') exec += c;
  }
  // TryExec: nothing happens when the package is gone
  Bytes text =
      "[Desktop Entry]\nType=Application\nName=Shlorp\nIcon=app.shlorp\nTryExec=" + startedAs() +
      "\nExec=\"" + exec + "\" --quiet\n";
  g_file_set_contents(file.c_str(), text.c_str(), gssize(text.size()), nullptr);
}

/// Only one runs. Starting it again opens the list, so any desktop can have a shortcut for it.
static GApplication *one;
static bool handOver(bool quiet) {
  one = g_application_new("app.shlorp", GApplicationFlags(0));
  g_signal_connect(one, "activate", G_CALLBACK(+[] { app->toggle(); }), nullptr);
  if (!g_application_register(one, nullptr, nullptr) || !g_application_get_is_remote(one))
    return false;
  if (!quiet) g_application_activate(one);
  g_dbus_connection_flush_sync(g_application_get_dbus_connection(one), nullptr, nullptr);
  return true;
}
/// So that the one that starts after us is the only one.
static void letGo() {
  auto *bus = one ? g_application_get_dbus_connection(one) : nullptr;
  if (!bus) return;
  auto *answer = g_dbus_connection_call_sync(
      bus, "org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus", "ReleaseName",
      g_variant_new("(s)", "app.shlorp"), nullptr, G_DBUS_CALL_FLAGS_NONE, 1000, nullptr, nullptr);
  if (answer) g_variant_unref(answer);
}
/// The first report can come at launch, and is no news.
static void noticeNetworks() {
  static const int64_t began = steadyMs();
  g_signal_connect(g_network_monitor_get_default(), "network-changed",
                   G_CALLBACK(+[](GNetworkMonitor *, gboolean, void *) {
                     if (steadyMs() - began > 3000) app->link.networkChanged();
                   }),
                   nullptr);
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
  startNewest(words);
  bool quiet = false, updated = false;
  for (int i = 1; i < count; i++) {
    quiet |= !strcmp(words[i], "--quiet");
    updated |= !strcmp(words[i], "--updated");
  }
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
  if (isNew()) setOpensAtLogin(true);
  static App it(load(), computerName());
  app = &it;
  makeWindow();
  app->board.start();
  app->browseAgain();
  app->link.start();
  everyTenMinutes();
  noticeWakingUp();
  noticeNetworks();
  if (!testing() || getenv("DBUS_SESSION_BUS_ADDRESS")) showIcon();
  if (!testing() || getenv("SHLORP_UPDATES"))
    after(testing() ? 0 : 15'000, [] { app->checkForUpdate(); });
  if (!testing() || getenv("SHLORP_KEYS")) takeShortcut();
#ifdef DEBUG
  if (testing()) remoteControl();
#endif
  if (app->link.circle.devices.empty())
    app->link.startPairing();
  else if (updated)
    app->tell("Shlorp " SHLORP_VERSION, "Up to date");
  else if (!testing() && !quiet)
    app->openUp(false);
  loop(drawIfNeeded);
  app->keepHistory(true);
  if (!wantsRestart()) app->swap();  // who never clicks Restart gets the update the next time
  app->link.stop();
  app->board.store();
  goodbye();
  app->board.tidy({});
  if (!wantsRestart()) return 0;
  letGo();
  sigprocmask(SIG_SETMASK, &before, nullptr);
  restart();
  return 1;
}
