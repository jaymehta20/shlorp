// Another app that copies something, until somebody else does. Only for X11: there an app needs no
// window for it. Run: copy <type> <file> [<type> <file>]...
#include <gtk/gtk.h>
#include <vector>

int main(int count, char **words) {
  gtk_init(&count, &words);
  std::vector<GtkTargetEntry> types;
  for (int i = 1; i + 1 < count; i += 2)
    types.push_back({words[i], 0, guint(i + 1)});
  gtk_clipboard_set_with_data(
      gtk_clipboard_get(GDK_SELECTION_CLIPBOARD), types.data(), guint(types.size()),
      [](GtkClipboard *, GtkSelectionData *d, guint which, void *words) {
        char *b = nullptr;
        gsize n = 0;
        g_file_get_contents(static_cast<char **>(words)[which], &b, &n, nullptr);
        gtk_selection_data_set(d, gtk_selection_data_get_target(d), 8,
                               reinterpret_cast<guchar *>(b), int(n));
        g_free(b);
      },
      [](GtkClipboard *, void *) { gtk_main_quit(); }, words);
  gtk_main();
}
