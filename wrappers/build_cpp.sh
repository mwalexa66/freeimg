#!/bin/sh
set -e
g++ -std=c++17 -Wall -Wextra -Werror -O2 -I../src -I. cpp_demo.cpp ../lib/libfreeimg_static.a -lm -lpthread -o cpp_demo
./cpp_demo
rm -f cpp_demo
