#!/bin/sh
set -e

echo "=== Building test_freeimg (static) ==="
gcc -ansi -pedantic -Wall -Wextra -Werror -O2 -DEXPORT= -I../src test_freeimg.c ../lib/libfreeimg_static.a -lm -lpthread -o test_freeimg_static
./test_freeimg_static

if [ -f ../lib/libfreeimg.so ]; then
    echo "=== Building test_freeimg (shared .so) ==="
    gcc -ansi -pedantic -Wall -Wextra -Werror -O2 -DEXPORT= -I../src test_freeimg.c -L../lib -lfreeimg -Wl,-rpath,'$ORIGIN/../lib' -lm -lpthread -o test_freeimg_so
    ./test_freeimg_so
fi

if command -v valgrind >/dev/null 2>&1; then
    echo "=== Running Valgrind leak check ==="
    valgrind --leak-check=full --error-exitcode=1 ./test_freeimg_static
fi

rm -f test_freeimg_static test_freeimg_so
