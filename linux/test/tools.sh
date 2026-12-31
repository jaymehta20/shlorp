#!/bin/bash
# Two small programs for the tests, in the machine of box.sh: another app that copies, and a mouse.
set -euo pipefail
cd /w/linux/test

read -ra gtk <<<"$(pkg-config --cflags --libs gtk+-3.0)"
g++ copy.cpp -o /build/copy "${gtk[@]}" &

wayland-scanner client-header /mouse.xml /build/wlr-virtual-pointer.h
wayland-scanner private-code /mouse.xml /build/wlr-virtual-pointer.c
gcc -c /build/wlr-virtual-pointer.c -o /build/wlr-virtual-pointer.o
g++ -std=c++20 -I/build click.cpp /build/wlr-virtual-pointer.o -o /build/click -lwayland-client
wait $!
