#!/bin/sh
# Builds every solution under ASan+UBSan and (threaded ones) TSan, runs the tests.
set -e
F="-std=c11 -D_POSIX_C_SOURCE=200809L -Wall -Wextra -Werror -Wshadow -Wconversion -g -O1 -pthread"
for f in lists memory strbits hashtable lru lpm ring tokenbucket bqueue sequence rwlock spinlock threadpool; do
  gcc $F -fsanitize=address,undefined -fno-sanitize-recover=all $f.c -o $f.asan && ./$f.asan
done
for f in ring tokenbucket bqueue sequence rwlock spinlock threadpool; do
  gcc $F -fsanitize=thread $f.c -o $f.tsan && TSAN_OPTIONS=halt_on_error=1 ./$f.tsan
done
