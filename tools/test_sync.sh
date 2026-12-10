#!/usr/bin/env bash
set -euo pipefail
project_dir=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
mkdir -p "$project_dir/.local/bluetooth-implementation"
g++ -std=c++11 -Wall -Wextra -Werror -pedantic -fsanitize=address,undefined \
 -I "$project_dir/include" "$project_dir/src/sync_state.cpp" "$project_dir/tests/test_sync.cpp" \
 -o "$project_dir/.local/bluetooth-implementation/test-sync"
"$project_dir/.local/bluetooth-implementation/test-sync"
g++ -std=c++11 -Wall -Wextra -Werror -pedantic -fsanitize=address,undefined \
 -I "$project_dir/include" "$project_dir/src/weather_parse.cpp" "$project_dir/tests/test_auto_sync.cpp" \
 -o "$project_dir/.local/bluetooth-implementation/test-auto-sync"
"$project_dir/.local/bluetooth-implementation/test-auto-sync"
