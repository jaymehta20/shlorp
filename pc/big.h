// What goes over when something big does: see "Something big" in ../PROTOCOL.md. The same rules as
// mac/Sources/Core/Big.swift.
#pragma once
#include "disk.h"
#include <mutex>

/// Everything that goes over, as one long line of bytes: the files one after the other. It is cut
/// in pieces of the same size, and a small file is only a part of one.
struct Tree {
  struct Entry {
    Bytes path;  // with / between folders, and also at the end when it is a folder
    uint64_t size = 0;
    int64_t changed = 0;
    Bytes from = {};  // where it is on this computer
    bool isFolder() const { return path.ends_with('/'); }
  };
  struct Part {
    size_t entry;
    uint64_t at;         // in that file
    size_t from, count;  // in the piece
  };
  static constexpr uint64_t piece = 512 << 10;
  static constexpr size_t most = 200'000;

  std::vector<Entry> entries;
  std::vector<uint64_t> starts;  // where each one begins in the line
  uint64_t size = 0;

  Tree() = default;
  explicit Tree(const std::vector<Bytes> &paths);  // what is on the disk
  static Tree parse(const Bytes &wire);            // from another device: no name is trusted
  Bytes wire() const;
  uint64_t pieces() const { return (size + piece - 1) / piece; }
  size_t length(uint64_t n) const { return size_t(std::min(piece, size - n * piece)); }
  std::vector<Part> parts(uint64_t piece) const;

 private:
  void add(Entry);
  void look(const Bytes &path, const Bytes &name, int deep);
};

/// Reads the pieces from the disk, for whoever is free to send the next one.
class Source {
 public:
  const Tree tree;
  Source(Tree, uint64_t from);
  std::optional<uint64_t> take();
  Bytes read(uint64_t piece);
  void left(uint64_t piece);
  uint64_t sent();
  void stop();  // nobody takes another one

 private:
  std::mutex door;
  uint64_t next, gone;
  const uint64_t begun;  // what the other side had already
  std::map<size_t, std::shared_ptr<DiskFile>> open;
  std::map<size_t, uint64_t> unread;  // what each file has still to give, in any order
};

/// Writes the pieces where they belong, in whatever order they come.
class Sink {
 public:
  const Tree tree;
  const Bytes list;
  Sink(Tree, Bytes list, Bytes folder);
  ~Sink();
  static void tidy(const Bytes &folder);  // what an app that was killed left behind
  void write(uint64_t piece, const Bytes &);
  uint64_t received();
  bool isFull() { return received() == tree.size; }
  uint64_t firstMissing();      // everything before this piece is here
  std::vector<Bytes> finish();  // gives it its own name, or one with a number

 private:
  const Bytes folder, hidden;
  std::mutex door;
  std::vector<bool> have;
  std::map<size_t, std::shared_ptr<DiskFile>> open;
  std::map<size_t, uint64_t> missing;
  uint64_t got = 0;
  bool finished = false;
};
