#!/bin/bash

set -eu
set -o pipefail

build_dir=${CATA_BUILD_DIR:-build}
plugin=${CATA_CLANG_TIDY_PLUGIN:-${build_dir}/tools/clang-tidy-plugin/libCataAnalyzerPlugin.so}
clang_tidy=${CATA_CLANG_TIDY:-clang-tidy}

# Tolerate GCC-built compile_commands driving clang-tidy (silence unknown
# -W flags) and dodge the clang>=22 c2y-extension warning on Catch2
# __COUNTER__ macros (llvm/llvm-project#189645).
extra_args=(
    --extra-arg=-Wno-unknown-warning-option
    --extra-arg=-DCATCH_CONFIG_NO_COUNTER
)

# Homebrew clang-tidy cannot infer Apple's libc++ headers from an Apple
# Clang compilation database (which commonly relies on driver defaults).
if [ "$(uname -s)" = Darwin ]; then
    sdk="$(xcrun --sdk macosx --show-sdk-path)"
    if [ ! -d "$sdk/usr/include/c++/v1" ]; then
        echo "Apple SDK libc++ headers not found at $sdk" >&2
        exit 2
    fi
    extra_args+=(
        --extra-arg=-isysroot --extra-arg="$sdk"
        --extra-arg=-nostdinc++
        --extra-arg=-isystem --extra-arg="$sdk/usr/include/c++/v1"
    )
fi

if [ -f "$plugin" ]
then
    set -x
    "$clang_tidy" --load="$plugin" --enable-check-profile --store-check-profile=clang-tidy-trace "${extra_args[@]}" "$@"
else
    set -x
    "$clang_tidy" "${extra_args[@]}" "$@"
fi
