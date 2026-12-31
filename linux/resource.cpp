// The files inside the program: the husky and the font.
#include "app.h"

// The names are global because on ARM the linker loses local ones, and then every file is empty.
// clang-format off
#define FILE_INSIDE(id, path)                                  \
  asm(".section .rodata\n"                                     \
      ".globl file" #id ", file" #id "end\n"                   \
      "file" #id ": .incbin \"" path "\"\n"                    \
      "file" #id "end:\n"                                      \
      ".previous");                                            \
  extern const char file##id[] asm("file" #id), file##id##end[] asm("file" #id "end");
// clang-format on
FILE_INSIDE(1, "../shared/dog.png")
FILE_INSIDE(2, "../shared/dog-blink.png")
FILE_INSIDE(3, "../shared/dog-menu.png")
FILE_INSIDE(4, "../shared/qr.png")
FILE_INSIDE(400, "../pc/ui-400.ttf")
FILE_INSIDE(500, "../pc/ui-500.ttf")
FILE_INSIDE(600, "../pc/ui-600.ttf")

Bytes resource(int id) {
  switch (id) {
    case 1:
      return Bytes(file1, file1end);
    case 2:
      return Bytes(file2, file2end);
    case 3:
      return Bytes(file3, file3end);
    case 4:
      return Bytes(file4, file4end);
    case 400:
      return Bytes(file400, file400end);
    case 500:
      return Bytes(file500, file500end);
    case 600:
      return Bytes(file600, file600end);
  }
  return "";
}
