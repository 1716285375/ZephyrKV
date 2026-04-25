#!/usr/bin/env bash
set -euo pipefail

BUILD_DIR="${1:-/home/jie/zz/project/ZephyrKV/build_memcheck}"
cd "$BUILD_DIR"

PASS=0
FAIL=0
SUITES=(
  slice_test status_test coding_test crc32_test
  skiplist_test memtable_test wal_test
  bloom_filter_test sstable_test
  db_test crash_recovery_test
)

for suite in "${SUITES[@]}"; do
  echo -n "  valgrind $suite ... "
  if valgrind \
        --leak-check=full \
        --show-leak-kinds=definite,indirect \
        --errors-for-leak-kinds=definite,indirect \
        --track-origins=yes \
        --error-exitcode=1 \
        --quiet \
        "./$suite" > /tmp/vg_"$suite".out 2>&1; then
    echo "PASS"
    PASS=$((PASS + 1))
  else
    echo "FAIL  (see /tmp/vg_${suite}.out)"
    FAIL=$((FAIL + 1))
    tail -20 /tmp/vg_"$suite".out
  fi
done

echo ""
echo "=== Valgrind memcheck: $PASS passed, $FAIL failed ==="
exit $FAIL
