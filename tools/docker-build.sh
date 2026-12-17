#!/bin/sh
# Builds the plugin in Ubuntu 24.04, the environment fooyin's Linux SDK is made in,
# so the result loads in the official fooyin 0.16.2 packages. ffmpeg and mpg123 are installed for the split tests.
# Output: build-docker/fooyin-cuesplitter-linux-x64.fyplugin
set -eu
cd "$(dirname "$0")/.."
FOOYIN_TAG=${FOOYIN_TAG:-v0.16.2}
SDK=fooyin-sdk-${FOOYIN_TAG#v}-linux-x64-qt6.4.tar.xz
mkdir -p build-docker/sdk
if [ ! -f build-docker/sdk/sdk-manifest.json ]; then
    curl -fL -o build-docker/sdk.tar.xz "https://github.com/fooyin/fooyin/releases/download/$FOOYIN_TAG/$SDK"
    tar -xJf build-docker/sdk.tar.xz -C build-docker/sdk --strip-components=1
fi
docker build -t fooyin-cuesplitter-build - <<'DOCKERFILE'
FROM ubuntu:24.04
RUN apt-get update && DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends \
    build-essential cmake ninja-build qt6-base-dev libgl1-mesa-dev ffmpeg mpg123
DOCKERFILE
docker run --rm -u "$(id -u):$(id -g)" -v "$PWD:/src" fooyin-cuesplitter-build \
    /src/tools/build.sh /src/build-docker/sdk /src/build-docker/out
cp build-docker/out/fooyin-cuesplitter-linux-x64.fyplugin build-docker/
