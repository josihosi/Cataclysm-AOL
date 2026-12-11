#!/usr/bin/env bash
# Run in a developer checkout; never use a runner with public PR credentials.
set -euo pipefail

cd "$(dirname "${BASH_SOURCE[0]}")/.."
export CATA_BUILD_DIR="${CATA_BUILD_DIR:-build/local-ci}"
export PATH="$PWD/build/local-tools/bin:$PWD/build/local-venv/bin:$PATH"
if [[ -z "${CATA_CLANG_TIDY:-}" ]] && command -v brew >/dev/null; then
    llvm="$(brew --prefix llvm@22 2>/dev/null || true)"
    if [[ -x "$llvm/bin/clang-tidy" ]]; then
        export PATH="$llvm/bin:$PATH"
        export CATA_CLANG_TIDY="$llvm/bin/clang-tidy"
    fi
fi
if [[ -n "${CATA_CLANG_TIDY:-}" && "$CATA_CLANG_TIDY" == */* ]]; then
    export PATH="$(dirname "$CATA_CLANG_TIDY"):$PATH"
fi

status=0
run() {
    local rc=0
    "$@" || rc=$?
    if [[ "$rc" == 2 ]]; then
        if [[ "$status" == 0 ]]; then status=2; fi
    elif [[ "$rc" != 0 ]]; then
        status=1
    fi
}

# Refresh repository-built tools incrementally. External/Make caches remain
# usable without reconfiguring them, via the existing CATA_* overrides.
if [[ -f "$CATA_BUILD_DIR/CMakeCache.txt" &&
      "${CATA_BUILD_DIR}" == build/local-ci ]]; then
    cmake --build "$CATA_BUILD_DIR" --target CataAnalyzerPlugin json_formatter
fi

lint_args=(--base "${BASE:-HEAD}" --known-only)
if [[ "$#" -gt 0 ]]; then
    lint_args+=(--files "$@")
fi
run python3 -u tools/check_changed_source.py "${lint_args[@]}"
run python3 -m unittest tools.check_changed_source_test

# Run the existing custom rule fixtures, independent of the game or live saves.
lint_tests="$CATA_BUILD_DIR/tools/clang-tidy-plugin/test"
if [[ -f "$lint_tests/lit.site.cfg" ]] && command -v lit >/dev/null &&
   command -v clang-tidy >/dev/null && command -v FileCheck >/dev/null; then
    run lit -sv "$lint_tests"
else
    echo "INCOMPLETE: configure/build the LLVM plugin and install lit (see Developer Tooling)"
    if [[ "$status" == 0 ]]; then status=2; fi
fi

if [[ -n "${TEST_FILTER:-}" ]]; then
    if cmake --build "$CATA_BUILD_DIR" --target "${CATA_TEST_TARGET:-cata_test}"; then
        profile=$(mktemp -d)
        trap 'rm -rf -- "$profile"' EXIT
        run "$CATA_BUILD_DIR/tests/${CATA_TEST_TARGET:-cata_test}" --user-dir="$profile" "$TEST_FILTER"
    else
        status=1
    fi
fi

exit "$status"
