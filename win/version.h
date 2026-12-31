#pragma once
#include "build/number.h"  // made by build.sh from ../VERSION
#define SHLORP_UPDATES "https://getshlorp.vercel.app/latest.txt"
// clang-format off: release.py looks for the key in one piece
#define SHLORP_KEY "043c0f5004693a25088f72762607cdac117379b35826aa1a74961f5eea8fa47e0c59d3c82891f9f62836a3addc89bbbc6f38669773201bae5b6ba8388ec85285e3"
inline constexpr bool canUpdate = true;
