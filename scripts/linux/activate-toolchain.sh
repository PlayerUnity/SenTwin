# Source this file inside a shell; it does not change system packages/settings.
sentwin_source_root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../.." && pwd)
export SENTWIN_TOOLS_ROOT=${SENTWIN_TOOLS_ROOT:-"$HOME/sentwin-tools"}
export SENTWIN_COMPILER_PREFIX=${SENTWIN_COMPILER_PREFIX:-"$SENTWIN_TOOLS_ROOT/compiler"}
export VCPKG_ROOT=${VCPKG_ROOT:-"$SENTWIN_TOOLS_ROOT/vcpkg"}
export PATH="$SENTWIN_COMPILER_PREFIX/bin:$SENTWIN_TOOLS_ROOT/dotnet:$PATH"
export LD_LIBRARY_PATH="$SENTWIN_COMPILER_PREFIX/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
export CC="$sentwin_source_root/scripts/linux/compiler-wrapper.sh $SENTWIN_COMPILER_PREFIX/bin/x86_64-conda-linux-gnu-gcc"
export CXX="$sentwin_source_root/scripts/linux/compiler-wrapper.sh $SENTWIN_COMPILER_PREFIX/bin/x86_64-conda-linux-gnu-c++"
export ASM="$SENTWIN_COMPILER_PREFIX/bin/x86_64-conda-linux-gnu-gcc --sysroot=/"
export VCPKG_MAX_CONCURRENCY=${VCPKG_MAX_CONCURRENCY:-2}
export VCPKG_FORCE_SYSTEM_BINARIES=1
if command -v kysec_set >/dev/null; then
    export SENTWIN_KYSEC_LABEL_OUTPUTS=1
fi
