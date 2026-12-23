#!/bin/bash
# Build and run the Key Sign demo.
#   ./build.sh         build, then run
#   ./build.sh --rm    wipe the build dir first (clean build)
#   ./build.sh --no-run build only, do not launch

NO_RUN=0
for arg in "$@"; do
    if [ "$arg" == "--rm" ]; then
        rm -rf build/
    fi
    if [ "$arg" == "--no-run" ]; then
        NO_RUN=1
    fi
done

# Qt 6 kit. Override on other machines with:  QT_DIR=/path/to/6.8.3/gcc_64 ./build.sh
QT_DIR="${QT_DIR:-$HOME/Qt68/6.8.3/gcc_64}"

mkdir -p build
cd build || exit 1

cmake \
-DCMAKE_BUILD_TYPE=Release \
-DCMAKE_PREFIX_PATH="$QT_DIR" .. || exit 1
make -j"$(nproc)" || exit 1

export LD_LIBRARY_PATH=$QT_DIR/lib:$LD_LIBRARY_PATH

if [ "$NO_RUN" == "0" ]; then
    ./appKeySignDemo
fi
