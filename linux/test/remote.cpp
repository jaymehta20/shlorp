// Lets a test drive the real app: see ../../test/door.h. A copy is made by another program, so it
// comes in like anybody's.
#include "../../test/door.h"
#include "../linux.h"
#include <algorithm>
#include <gdk/gdkwayland.h>

struct AppDoor : Door {
  explicit AppDoor(std::function<void(const Clip &)> arrived) : Door(app->link, app->history) {
    link.arrived = [this, arrived](const Clip &c) {
      arrived(c);
      if (history.clips[0].id == c.id && !c.late) put(c);
    };
    app->board.copied = [this, copied = app->board.copied](const Clip &c) {
      copied(c);
      put(history.clips[0]);
    };
    app->openLink = [](const Bytes &to) { printf("opens %s\n", to.c_str()); };
    app->showFiles = [](auto &paths) { printf("shows %s\n", paths[0].c_str()); };
  }

 private:
  /// What is copied, as names of forms and what is in them.
  void offer(const std::vector<std::pair<Bytes, Bytes>> &forms) {
    static int turn = 0;
    Bytes folder = "/tmp/copied-" + std::to_string(getpid()), all;
    makeFolders(folder);
    for (auto &[type, what] : forms) {
      Bytes file = folder + "/" + std::to_string(turn++ % 20);
      std::ofstream(file) << what;
      all += " '" + type + "' " + file;
    }
    bool onWayland = GDK_IS_WAYLAND_DISPLAY(gdk_display_get_default());
    Bytes command =
        onWayland ? "set --" + all + "; wl-copy -t \"$1\" <\"$2\"" : "/build/copy" + all;
    command += " >/dev/null 2>&1 &";
    if (system(command.c_str())) printf("cannot copy\n");
  }
  void offerFiles(const Bytes &how, const Bytes &all) {
    Bytes list, gnome = how;
    std::stringstream paths(all);
    for (Bytes path; std::getline(paths, path, '|');) {
      char *uri = g_filename_to_uri(path.c_str(), nullptr, nullptr);
      list += Bytes(uri) + "\r\n";
      gnome += "\n" + Bytes(uri);
      g_free(uri);
    }
    offer({{"text/uri-list", list}, {"x-special/gnome-copied-files", gnome}});
  }
  void copy(const Clip &c) override {
    offer({{!c.image                          ? "text/plain;charset=utf-8"
            : c.text().starts_with("\x89PNG") ? "image/png"
                                              : "image/jpeg",
            c.text()}});
  }
  void copyFiles(const Bytes &all) override { offerFiles("copy", all); }
  void other(const Bytes &word, const Bytes &rest) override {
    if (word == "cutfile") offerFiles("cut", rest);
    if (word == "secret") offer({{"UTF8_STRING", rest}, {"x-kde-passwordManagerHint", "secret"}});
    if (word == "open") app->openUp(false);
    if (word == "toggle") app->toggle();
    if (word == "updates") app->checkForUpdate(true);
    if (word == "install") app->install();
    if (word == "shut") app->close();
    if (word == "clear") app->clear();
    if (word == "take" && !app->rows.empty()) app->takeOffer(Clip(app->rows[0]));
    if (word == "news") app->tell(rest, "Ready to paste");
    if (word == "forget") app->forgetAfter = atoi(rest.c_str());
    if (word == "speed") {
      std::vector<int64_t> all;
      for (int i = 0; i < 40; i++) {
        app->close(false);
        int64_t began = g_get_monotonic_time();
        app->openUp(false, false);
        all.push_back(g_get_monotonic_time() - began);
      }
      app->close(false);
      std::sort(all.begin(), all.end());
      printf("speed open: middle %d us, worst %d us\n", int(all[20]), int(all[39]));
    }
  }
  static Bytes progress() {
    for (auto &c : app->rows)
      if (auto p = app->link.progress(c.id)) return words(*p);
    return "-";
  }
  Bytes more() override {
    static const char *faces[] = {"idle", "news", "list", "looking", "code", "first"};
    Bytes s = Bytes(" | face ") + faces[int(app->face)] + " | at " + std::to_string(app->at()) +
              " | offer " + (app->at() < 0 ? "" : app->offer(app->rows[size_t(app->at())])) +
              " | big " + app->tooBig + " | progress " + progress() + " | tall " +
              std::to_string(int(app->listHeight())) + " | peek " +
              (app->peek ? app->peek->detail : "-") + " | search [" + app->query + "] | update " +
              (app->update ? app->update->version : "-") + " | shows [";
    for (auto &c : app->rows)
      s += "\"" + c.title + "\" ";
    // where a test can click, from the middle of the top edge
    auto *picture = drawn(app->canvas);
    float half =
        picture ? float(cairo_image_surface_get_width(picture)) / app->canvas.scale / 2 : 0;
    s += "] | places [";
    for (auto &h : app->hits)
      s += std::to_string(int(h.box.x + h.box.w / 2 - half)) + "," +
           std::to_string(int(h.box.y + h.box.h / 2)) + " ";
    return s + "]";
  }
};

void remoteControl() {
  static AppDoor door(app->link.arrived);
  whenReadable(0, [] {
    if (!door.read()) quit();
  });
}
