// The clipboard of X11, through GTK, which also cuts big copies in pieces.
#include "linux.h"
#include <algorithm>
#include <gtk/gtk.h>

struct X11 : Clipboard {
  Board &board;
  GtkClipboard *it = gtk_clipboard_get(GDK_SELECTION_CLIPBOARD);

  explicit X11(Board &b) : board(b) {
    g_signal_connect(it, "owner-change",
                     G_CALLBACK(+[](GtkClipboard *, GdkEventOwnerChange *e, X11 *me) {
                       if (e->reason == GDK_OWNER_CHANGE_NEW_OWNER) me->look();
                     }),
                     this);
  }
  void look() {
    gtk_clipboard_request_targets(
        it,
        [](GtkClipboard *, GdkAtom *atoms, int n, void *me) {
          Types types;
          for (int i = 0; i < n; i++) {
            char *name = gdk_atom_name(atoms[i]);
            types.push_back(name);
            g_free(name);
          }
          if (n > 0) static_cast<X11 *>(me)->board.offered(types);
        },
        this);
  }
  void fetch(const Bytes &type, std::function<void(Bytes)> act) override {
    gtk_clipboard_request_contents(
        it, gdk_atom_intern(type.c_str(), FALSE),
        [](GtkClipboard *, GtkSelectionData *d, void *p) {
          std::unique_ptr<std::function<void(Bytes)>> act(
              static_cast<std::function<void(Bytes)> *>(p));
          int n = 0;
          auto *b = gtk_selection_data_get_data_with_length(d, &n);
          (*act)(b &&n > 0 ? Bytes(reinterpret_cast<const char *>(b), size_t(n)) : "");
        },
        new std::function<void(Bytes)>(std::move(act)));
  }
  void store() override { gtk_clipboard_store(it); }  // does nothing when it is not ours
  bool offer(const Types &types) override {
    std::vector<GtkTargetEntry> all;
    for (auto &t : types)
      all.push_back({const_cast<char *>(t.c_str()), 0, 0});
    gtk_clipboard_set_with_data(
        it, all.data(), guint(all.size()),
        [](GtkClipboard *, GtkSelectionData *d, guint, void *me) {
          GdkAtom type = gtk_selection_data_get_target(d);
          char *name = gdk_atom_name(type);
          static_cast<X11 *>(me)->board.paste(name, [&](const Bytes &b) {
            gtk_selection_data_set(d, type, 8, reinterpret_cast<const guchar *>(b.data()),
                                   int(b.size()));
          })();
          g_free(name);
        },
        [](GtkClipboard *, void *) {}, this);
    // a password must not stay with a clipboard manager
    if (std::find(types.begin(), types.end(), "x-kde-passwordManagerHint") == types.end())
      gtk_clipboard_set_can_store(it, all.data(), gint(all.size()));
    return true;
  }
};
std::unique_ptr<Clipboard> x11(Board &b) {
  return std::make_unique<X11>(b);
}
