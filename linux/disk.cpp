// Files and folders on Linux, and on the Mac for the tests.
#include "../pc/disk.h"
#include <cerrno>
#include <cstdio>
#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>

[[noreturn]] static void trouble(const char *what) {
  throw NoDisk(what, errno == ENOSPC || errno == EDQUOT);
}
static Info infoOf(const struct stat &s) {
#ifdef __APPLE__
  auto &t = s.st_mtimespec;
#else
  auto &t = s.st_mtim;
#endif
  return {S_ISDIR(s.st_mode), S_ISDIR(s.st_mode) ? 0 : uint64_t(s.st_size),
          int64_t(t.tv_sec) * 1000 + t.tv_nsec / 1'000'000};
}

DiskFile::DiskFile(const Bytes &path, bool writes) : path(path) {
  int how = writes ? O_WRONLY | O_CREAT : O_RDONLY;
  file = ::open(path.c_str(), how | O_CLOEXEC | O_NOFOLLOW, 0644);
  if (file < 0) trouble("open");
}
DiskFile::~DiskFile() {
  close(int(file));
}
void DiskFile::read(uint64_t at, char *to, size_t n) {
  while (n) {
    auto got = pread(int(file), to, n, off_t(at));
    if (got < 0 && errno == EINTR) continue;
    if (got <= 0) throw Bad("changed");
    at += uint64_t(got);
    to += got;
    n -= size_t(got);
  }
}
void DiskFile::write(uint64_t at, const char *from, size_t n) {
  while (n) {
    auto put = pwrite(int(file), from, n, off_t(at));
    if (put < 0 && errno == EINTR) continue;
    if (put <= 0) trouble("write");
    at += uint64_t(put);
    from += put;
    n -= size_t(put);
  }
}
Info DiskFile::info() const {
  struct stat s;
  if (fstat(int(file), &s)) trouble("info");
  return infoOf(s);
}
void DiskFile::finish(int64_t changed) {
  if (changed <= 0) return;
  timespec at{time_t(changed / 1000), long(changed % 1000) * 1'000'000}, both[]{at, at};
  futimens(int(file), both);
}

std::optional<Info> infoOf(const Bytes &path) {
  struct stat s;
  if (lstat(path.c_str(), &s) || !(S_ISREG(s.st_mode) || S_ISDIR(s.st_mode))) return {};
  return infoOf(s);
}
std::vector<Bytes> namesIn(const Bytes &folder) {
  std::vector<Bytes> all;
  DIR *d = opendir(folder.c_str());
  if (!d) return all;
  while (dirent *e = readdir(d))
    if (Bytes name = e->d_name; name != "." && name != "..") all.push_back(name);
  closedir(d);
  return all;
}
void makeFolder(const Bytes &path) {
  for (size_t at = 0; at != Bytes::npos;) {
    at = path.find('/', at + 1);
    if (mkdir(path.substr(0, at).c_str(), 0755) && errno != EEXIST && at == Bytes::npos)
      trouble("folder");
  }
}
bool moveTo(const Bytes &from, const Bytes &to) {
#ifdef __APPLE__
  int moved = renamex_np(from.c_str(), to.c_str(), RENAME_EXCL);
#else
  int moved = renameat2(AT_FDCWD, from.c_str(), AT_FDCWD, to.c_str(), RENAME_NOREPLACE);
#endif
  if (!moved) return true;
  if (errno == EEXIST) return false;
  if (errno != EINVAL && errno != ENOSYS && errno != ENOTSUP) trouble("name");
  // some network drives cannot promise that, so look first
  struct stat s;
  if (!lstat(to.c_str(), &s)) return false;
  if (rename(from.c_str(), to.c_str())) trouble("name");
  return true;
}
void removeAll(const Bytes &path) {
  auto info = infoOf(path);
  if (!info || !info->isFolder) return void(unlink(path.c_str()));
  for (auto &name : namesIn(path))
    removeAll(path + "/" + name);
  rmdir(path.c_str());
}
uint64_t roomIn(const Bytes &folder) {
  struct statvfs s;
  return statvfs(folder.c_str(), &s) ? UINT64_MAX : uint64_t(s.f_bavail) * s.f_frsize;
}
Bytes sameName(Bytes s) {
  // shortcut: only a to z, other letters when something on Linux cannot tell them apart
  for (char &c : s)
    c = char(tolower(uint8_t(c)));
  return s;
}
Bytes allowed(const Bytes &name) {
  return name;
}
