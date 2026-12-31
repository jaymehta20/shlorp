// Where it starts.
#include "app.h"
#include <clocale>
#include <csignal>
#include <cstdlib>
#include <sys/signalfd.h>
#include <unistd.h>

static Bytes computerName() {
#ifdef DEBUG
  if (const char *name = getenv("SHLORP_NAME"))
    return name;
#endif
  char name[256] = "";
  gethostname(name, sizeof name - 1);
  return *name ? name : "Linux";
}

static void everyTenMinutes(Link &link) { // rarely: every ping wakes the phone
  after(600'000, [&link] {
    link.check();
    everyTenMinutes(link);
  });
}

int main() {
  setlocale(LC_CTYPE,
            "C.UTF-8");     // copies are UTF-8, whatever the terminal says
  signal(SIGPIPE, SIG_IGN); // a device that hangs up shows at the next write
  sigset_t goodbyes;
  sigemptyset(&goodbyes);
  for (int s : {SIGINT, SIGTERM, SIGHUP})
    sigaddset(&goodbyes, s);
  sigprocmask(SIG_BLOCK, &goodbyes,
              nullptr); // before Avahi's thread, which gets the same
  whenReadable(signalfd(-1, &goodbyes, SFD_CLOEXEC), quit);

  Bytes name = computerName();
  Link link(load(), name,
            windows); // to the others: a computer that is not a Mac
  History history;
  link.save = save;
  link.arrived = [&](const Clip &c) { history.add(c); };
  link.announce = [&] { announce(name, link.circle.port, link.circle.id); };
  browse([&](auto all) { link.around(std::move(all)); });
#ifdef DEBUG
  if (getenv("SHLORP_TEST"))
    remoteControl(link, history);
#endif
  link.start();
  everyTenMinutes(link);
  loop();
  link.stop();
  goodbye();
}
