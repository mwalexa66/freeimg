#!/bin/sh
set -e

echo "=== Building debug static archive for Valgrind ==="
(cd .. && make -f Makefile.static BUILD=debug all)

echo "=== Compiling valgrind_all_demo (strict ANSI C89, -g3 -O0) ==="
gcc -ansi -pedantic -Wall -Wextra -Werror -g3 -O0 -DEXPORT= \
    -I../src valgrind_all_demo.c ../lib/libfreeimg_static.a -lm -lpthread \
    -o valgrind_all_demo

if command -v valgrind >/dev/null 2>&1; then
    echo "=== Running Valgrind full leak & memory check ==="
    valgrind --leak-check=full \
             --show-leak-kinds=all \
             --track-origins=yes \
             --errors-for-leak-kinds=all \
             --error-exitcode=1 \
             ./valgrind_all_demo
else
    echo "=== Valgrind not installed; running native custom-allocator leak check ==="
    ./valgrind_all_demo
fi

rm -f valgrind_all_demo
