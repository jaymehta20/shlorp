// The icon next to the clock: a StatusNotifierItem on the session bus. KDE, Cinnamon, XFCE, waybar
// and others show it; GNOME does with the AppIndicator extension, which Ubuntu has. Without any of
// them there is none.
#include "linux.h"
#include <gio/gio.h>
#include <cstring>
#include <unistd.h>

static constexpr const char *place = "/StatusNotifierItem", *kind = "org.kde.StatusNotifierItem";
static constexpr const char *menuPath = "/StatusNotifierItem/menu";
static constexpr const char *watcher = "org.kde.StatusNotifierWatcher";
static constexpr const char *look = "org.freedesktop.appearance";
static constexpr const char *settings = "org.freedesktop.portal.Settings";
static GDBusConnection *bus;
static bool light = false;  // the desktop is light, so the icon is black

static const char description[] = R"xml(<node><interface name="org.kde.StatusNotifierItem">
  <method name="Activate"><arg type="i" direction="in"/><arg type="i" direction="in"/></method>
  <property name="Category" type="s" access="read"/>
  <property name="Id" type="s" access="read"/>
  <property name="Title" type="s" access="read"/>
  <property name="Status" type="s" access="read"/>
  <property name="IconName" type="s" access="read"/>
  <property name="IconPixmap" type="a(iiay)" access="read"/>
  <property name="ToolTip" type="(sa(iiay)ss)" access="read"/>
  <property name="ItemIsMenu" type="b" access="read"/>
  <property name="Menu" type="o" access="read"/>
  <signal name="NewIcon"/>
</interface><interface name="com.canonical.dbusmenu">
  <method name="GetLayout">
    <arg type="i" direction="in"/><arg type="i" direction="in"/><arg type="as" direction="in"/>
    <arg type="u" direction="out"/><arg type="(ia{sv}av)" direction="out"/>
  </method>
  <method name="GetGroupProperties">
    <arg type="ai" direction="in"/><arg type="as" direction="in"/>
    <arg type="a(ia{sv})" direction="out"/>
  </method>
  <method name="GetProperty">
    <arg type="i" direction="in"/><arg type="s" direction="in"/><arg type="v" direction="out"/>
  </method>
  <method name="Event">
    <arg type="i" direction="in"/><arg type="s" direction="in"/><arg type="v" direction="in"/>
    <arg type="u" direction="in"/>
  </method>
  <method name="AboutToShow"><arg type="i" direction="in"/><arg type="b" direction="out"/></method>
  <property name="Version" type="u" access="read"/>
  <property name="Status" type="s" access="read"/>
  <property name="TextDirection" type="s" access="read"/>
  <property name="IconThemePath" type="as" access="read"/>
</interface></node>)xml";

/// The husky, as big as it is and twice as big for a sharp screen.
static GVariant *icon() {
  static const Pic dog = [] {
    Bytes b = resource(3);
    return decode(b.data(), b.size());
  }();
  GVariantBuilder all;
  g_variant_builder_init(&all, G_VARIANT_TYPE("a(iiay)"));
  for (int big : {1, 2}) {
    int w = dog.w * big, h = dog.h * big;
    Bytes px;
    for (int i = 0; i < w * h; i++) {
      uint32_t dot = dog.px[size_t(i / w / big * dog.w + i % w / big)];
      px += char(dot >> 24);
      px.append(3, light ? 0 : char(0xFF));
    }
    g_variant_builder_add(&all, "(ii@ay)", w, h,
                          g_variant_new_fixed_array(G_VARIANT_TYPE_BYTE, px.data(), px.size(), 1));
  }
  return g_variant_builder_end(&all);
}
static GVariant *tell(GDBusConnection *, const char *, const char *, const char *, const char *what,
                      GError **, void *) {
  Bytes name = what;
  if (name == "Category") return g_variant_new_string("ApplicationStatus");
  if (name == "Id") return g_variant_new_string("app.shlorp");
  if (name == "Status") return g_variant_new_string("Active");
  if (name == "IconName") return g_variant_new_string("");
  if (name == "IconPixmap") return icon();
  if (name == "ToolTip") return g_variant_new("(sa(iiay)ss)", "", nullptr, "Shlorp", "");
  if (name == "ItemIsMenu") return g_variant_new_boolean(FALSE);
  if (name == "Menu") return g_variant_new_object_path(menuPath);
  return g_variant_new_string("Shlorp");
}
static void clicked(GDBusConnection *, const char *, const char *, const char *, const char *,
                    GVariant *where, GDBusMethodInvocation *call, void *) {
  int x, y;
  g_variant_get(where, "(ii)", &x, &y);
  g_dbus_method_invocation_return_value(call, nullptr);
  openAt(x, y);
}

// ---- its menu, for the panel to draw. GNOME shows no icon without one. The real one is in the
// list
static const std::vector<Item> choices{
    {"Open Shlorp", [] { app->openUp(false); }, {}, {}},
    {"Quit Shlorp", quit, {}, {}},
};
static bool isChoice(int id) {
  return id > 0 && size_t(id) <= choices.size();
}
/// What there is to know about a row. Row 0 is the menu around them.
static GVariant *about(int id) {
  GVariantBuilder all;
  g_variant_builder_init(&all, G_VARIANT_TYPE_VARDICT);
  if (isChoice(id))
    g_variant_builder_add(&all, "{sv}", "label",
                          g_variant_new_string(choices[size_t(id - 1)].title.c_str()));
  else
    g_variant_builder_add(&all, "{sv}", "children-display", g_variant_new_string("submenu"));
  return g_variant_builder_end(&all);
}
static GVariant *row(int id) {
  GVariantBuilder inside;
  g_variant_builder_init(&inside, G_VARIANT_TYPE("av"));
  if (!id)
    for (int i = 1; isChoice(i); i++)
      g_variant_builder_add(&inside, "v", row(i));
  return g_variant_new("(i@a{sv}av)", id, about(id), &inside);
}
static void menuCalled(GDBusConnection *, const char *, const char *, const char *, const char *how,
                       GVariant *with, GDBusMethodInvocation *call, void *) {
  Bytes name = how;
  GVariant *answer = nullptr;
  int id = 0;
  if (name == "GetGroupProperties") {
    GVariantBuilder all;
    g_variant_builder_init(&all, G_VARIANT_TYPE("a(ia{sv})"));
    GVariant *ids = g_variant_get_child_value(with, 0);
    size_t n = g_variant_n_children(ids);
    for (size_t i = 0; i < (n ? n : choices.size() + 1); i++) {  // none: all of them
      id = int(i);
      if (n) g_variant_get_child(ids, i, "i", &id);
      if (!id || isChoice(id)) g_variant_builder_add(&all, "(i@a{sv})", id, about(id));
    }
    g_variant_unref(ids);
    answer = g_variant_new("(a(ia{sv}))", &all);
  } else {
    g_variant_get_child(with, 0, "i", &id);
  }
  if (name == "GetLayout") answer = g_variant_new("(u@(ia{sv}av))", 1, row(isChoice(id) ? id : 0));
  if (name == "GetProperty") {
    const char *what;
    g_variant_get_child(with, 1, "&s", &what);
    GVariant *known = g_variant_ref_sink(about(id));
    GVariant *value = g_variant_lookup_value(known, what, nullptr);
    answer = g_variant_new("(v)", value ? value : g_variant_new_string(""));
    if (value) g_variant_unref(value);
    g_variant_unref(known);
  }
  if (name == "AboutToShow") answer = g_variant_new("(b)", FALSE);
  const char *event = "";
  if (name == "Event") g_variant_get_child(with, 1, "&s", &event);
  bool chosen = isChoice(id) && Bytes(event) == "clicked";
  g_dbus_method_invocation_return_value(call, answer);  // `with` is gone after this
  if (chosen) choices[size_t(id - 1)].act();
}
static GVariant *aboutMenu(GDBusConnection *, const char *, const char *, const char *,
                           const char *what, GError **, void *) {
  Bytes name = what;
  if (name == "Version") return g_variant_new_uint32(3);
  if (name == "Status") return g_variant_new_string("normal");
  if (name == "TextDirection") return g_variant_new_string("ltr");
  return g_variant_new_strv(nullptr, 0);
}

// ---- black or white
static void setLight(GVariant *v) {
  while (g_variant_is_of_type(v, G_VARIANT_TYPE_VARIANT))
    v = g_variant_get_variant(v);  // shortcut: keeps these few bytes, it only comes with a new look
  if (!g_variant_is_of_type(v, G_VARIANT_TYPE_UINT32)) return;
  // shortcut: a dark panel on a light desktop (Breeze Twilight) gets a black icon, no app can see
  // that
  light = g_variant_get_uint32(v) == 2;
  g_dbus_connection_emit_signal(bus, nullptr, place, kind, "NewIcon", nullptr, nullptr);
}
static void followLook() {
  const char *desktop = getenv("XDG_CURRENT_DESKTOP");
  if (desktop && strstr(desktop, "GNOME")) return;  // its bar is always dark
  const char *portal = "org.freedesktop.portal.Desktop", *at = "/org/freedesktop/portal/desktop";
  g_dbus_connection_signal_subscribe(
      bus, portal, settings, "SettingChanged", at, look, G_DBUS_SIGNAL_FLAGS_NONE,
      [](GDBusConnection *, const char *, const char *, const char *, const char *, GVariant *v,
         void *) {
        const char *group, *name;
        GVariant *value;
        g_variant_get(v, "(&s&sv)", &group, &name, &value);
        if (Bytes(name) == "color-scheme") setLight(value);
        g_variant_unref(value);
      },
      nullptr, nullptr);
  g_dbus_connection_call(
      bus, portal, at, settings, "Read", g_variant_new("(ss)", look, "color-scheme"),
      G_VARIANT_TYPE("(v)"), G_DBUS_CALL_FLAGS_NONE, -1, nullptr,
      [](GObject *, GAsyncResult *r, void *) {
        GVariant *v = g_dbus_connection_call_finish(bus, r, nullptr);
        if (!v) return;  // no portal: white, for a dark bar
        setLight(g_variant_get_child_value(v, 0));
        g_variant_unref(v);
      },
      nullptr);
}

void showIcon() {
  bus = g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, nullptr);
  if (!bus) return;
  static const GDBusInterfaceVTable does{clicked, tell, nullptr, {}},
      menu{menuCalled, aboutMenu, nullptr, {}};
  GDBusNodeInfo *info = g_dbus_node_info_new_for_xml(description, nullptr);
  g_dbus_connection_register_object(bus, place, info->interfaces[0], &does, nullptr, nullptr,
                                    nullptr);
  g_dbus_connection_register_object(bus, menuPath, info->interfaces[1], &menu, nullptr, nullptr,
                                    nullptr);
  g_dbus_node_info_unref(info);
  followLook();
  static const Bytes name = Bytes(kind) + "-" + std::to_string(getpid()) + "-1";
  g_bus_own_name_on_connection(bus, name.c_str(), G_BUS_NAME_OWNER_FLAGS_NONE, nullptr, nullptr,
                               nullptr, nullptr);
  // each time a panel starts
  g_bus_watch_name_on_connection(
      bus, watcher, G_BUS_NAME_WATCHER_FLAGS_AUTO_START,
      [](GDBusConnection *, const char *, const char *, void *) {
        g_dbus_connection_call(bus, watcher, "/StatusNotifierWatcher", watcher,
                               "RegisterStatusNotifierItem", g_variant_new("(s)", name.c_str()),
                               nullptr, G_DBUS_CALL_FLAGS_NONE, -1, nullptr, nullptr, nullptr);
      },
      nullptr, nullptr, nullptr);
}
