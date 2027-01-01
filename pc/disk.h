// Files and folders, as each system has them: win/disk.cpp and linux/disk.cpp. Paths are UTF-8, or
// whatever Linux takes, with / between the folders. Made to be used from several threads.
#pragma once
#include "core.h"

struct NoDisk : Bad {
  bool full;
  NoDisk(const char *what, bool full) : Bad(what), full(full) {}
};
struct Info {
  bool isFolder = false;
  uint64_t size = 0;
  int64_t changed = 0;  // in milliseconds since 1970
};
class DiskFile {
 public:
  DiskFile(const Bytes &path, bool writes);
  ~DiskFile();
  void read(uint64_t at, char *to, size_t n);
  void write(uint64_t at, const char *from, size_t n);
  Info info() const;
  void finish(int64_t changed);  // gives it its date, and says that it is a download

 private:
  Bytes path;
  intptr_t file;
};
std::optional<Info> infoOf(const Bytes &path);  // nothing for a link: it can lead anywhere
std::vector<Bytes> namesIn(const Bytes &folder);
void makeFolder(const Bytes &path);               // also the ones it is in
bool moveTo(const Bytes &from, const Bytes &to);  // false: something is there already
void removeAll(const Bytes &path);
uint64_t roomIn(const Bytes &folder);
Bytes allowed(const Bytes &name);  // some names mean something else to Windows
