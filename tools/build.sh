#!/bin/sh
# Inside an Ubuntu 24.04 environment: configure, build, test and package.
# Usage: tools/build.sh <fooyin-sdk-dir> <build-dir>
set -eu
cmake -S "$(dirname "$0")/.." -B "$2" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH="$1"
cmake --build "$2"
ctest --test-dir "$2" --output-on-failure
cmake --build "$2" --target package_plugin
