#!/usr/bin/env bash
set -euo pipefail
project_dir="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
test_binary="$(mktemp /tmp/keychain-logic.XXXXXX)"
trap 'rm -f "$test_binary"' EXIT
"${CXX:-g++}" -std=c++11 -Wall -Wextra -Werror -pedantic \
  -I "$project_dir/include" "$project_dir/src/app.cpp" "$project_dir/src/flappy.cpp" "$project_dir/src/snake.cpp" \
  "$project_dir/tests/test_logic.cpp" -o "$test_binary"
"$test_binary"
"${CXX:-g++}" -std=c++11 -Wall -Wextra -Werror -pedantic \
  -fsanitize=address,undefined -fno-omit-frame-pointer \
  -I "$project_dir/include" "$project_dir/src/app.cpp" \
  "$project_dir/src/flappy.cpp" "$project_dir/src/snake.cpp" "$project_dir/tests/test_flappy.cpp" \
  -o "$test_binary"
"$test_binary"
"${CXX:-g++}" -std=c++11 -Wall -Wextra -Werror -pedantic \
  -fsanitize=address,undefined -fno-omit-frame-pointer \
  -I "$project_dir/include" "$project_dir/src/app.cpp" \
  "$project_dir/src/flappy.cpp" "$project_dir/src/snake.cpp" \
  "$project_dir/tests/test_snake.cpp" -o "$test_binary"
"$test_binary"
