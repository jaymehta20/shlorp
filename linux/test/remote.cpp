// Lets a test drive the real app: see ../../test/door.h.
#include "../../test/door.h"
#include "../app.h"

void remoteControl(Link &link, History &history) {
  static Door door(link, history);
  whenReadable(0, [] {
    if (!door.read())
      quit();
  });
}
