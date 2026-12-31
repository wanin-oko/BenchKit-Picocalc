#!/bin/sh
# Cross-compile for the Luckfox Lyra from Linux/macOS with zig (static, musl),
# or natively on the Lyra itself with:  NATIVE=1 ./build.sh
set -e
cd "$(dirname "$0")"
VERSION=${VERSION:-2.0.0}
mkdir -p dist
SRC=$(find src -name '*.cpp')
if [ -n "$NATIVE" ]; then
  ${CXX:-g++} -std=c++17 -O2 -Wall -pthread -DBENCHKIT_VERSION="\"$VERSION\"" -o dist/benchkit $SRC
else
  zig c++ -target arm-linux-musleabihf -mcpu=cortex_a7 -std=c++17 -O2 -Wall -static -s \
    -DBENCHKIT_VERSION="\"$VERSION\"" -o dist/benchkit $SRC
fi
cp deploy/* dist/
echo "built dist/benchkit"
