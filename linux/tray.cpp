// The icon next to the clock: a StatusNotifierItem on the session bus. KDE, Cinnamon, XFCE, waybar
// and others show it; GNOME does with the AppIndicator extension. Without any of them there is
// none.
#include "linux.h"
#include <gio/gio.h>
#include <unistd.h>

static constexpr const char *place = "/StatusNotifierItem", *kind = "org.kde.StatusNotifierItem";
static constexpr const char *watcher = "org.kde.StatusNotifierWatcher";
static constexpr const char *look = "org.freedesktop.appearance";
static constexpr const char *settings = "org.freedesktop.portal.Settings";
static GDBusConnection *bus;
static bool light = false;  // the desktop is light, so the icon is black

static const char description[] = R"xml(<node><interface name="org.kde.StatusNotifierItem">
  <method name="Activate"><arg type="i" direction="in"/><arg type="i" direction="in"/></method>
  <method name="ContextMenu"><arg type="i" direction="in"/><arg type="i" direction="in"/></method>
  <property name="Category" type="s" access="read"/>
  <property name="Id" type="s" access="read"/>
  <property name="Title" type="s" access="read"/>
  <property name="Status" type="s" access="read"/>
  <property name="IconName" type="s" access="read"/>
  <property name="IconPixmap" type="a(iiay)" access="read"/>
  <property name="ToolTip" type="(sa(iiay)ss)" access="read"/>
  <property name="ItemIsMenu" type="b" access="read"/>
  <signal name="NewIcon"/>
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
  return g_variant_new_string("Shlorp");
}
static void clicked(GDBusConnection *, const char *, const char *, const char *, const char *how,
                    GVariant *where, GDBusMethodInvocation *call, void *) {
  int x, y;
  g_variant_get(where, "(ii)", &x, &y);
  g_dbus_method_invocation_return_value(call, nullptr);
  Bytes(how) == "Activate" ? openAt(x, y) : menuAt(x, y);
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
  static const GDBusInterfaceVTable does{clicked, tell, nullptr, {}};
  GDBusNodeInfo *info = g_dbus_node_info_new_for_xml(description, nullptr);
  g_dbus_connection_register_object(bus, place, info->interfaces[0], &does, nullptr, nullptr,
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
