# Experimental Linux terminal build with FTLC

This branch tracks C++ compatibility work based on CAOL dev `78992eef6c6bba4c4f1d312e253c97c912ad8d78`.
The compiler is [josihosi/ftlc at 0795237](https://github.com/josihosi/ftlc/commit/07952373a86256e75337a275564313b83ff42d07), based on FTLC 0.4.28. The version string alone cannot distinguish the patched build.

Use a disposable x86-64 Linux checkout with no personal saves, credentials or network access.
The build was developed in the GCC 14 Bookworm image
`gcc:14-bookworm@sha256:5e927c284bf55a7dc796262e311a0703344f62f41f5621eb56843111b1d37e15`.
Use absolute paths without spaces. Keep the compiler, sources and dependencies at the same paths while building.
FTLC object files contain source text and paths. Keep them private.

## Current status

The Linux terminal executable links and runs `--version` and `--help`. **It is not playable yet.** With application revision `a1c6a13c`, both the optimized and unoptimized builds stopped during `--check-mods dda` while loading terrain. A separate new-world run stopped during monster loading in game setup before the first save. Both paths go through `generic_factory<T>::load`. These observations do not identify the root cause. No turn, save or reload has passed.

## Inputs

* Build the pinned compiler using its [bootstrap instructions](https://github.com/josihosi/ftlc/blob/07952373a86256e75337a275564313b83ff42d07/docs/build.md). The experiment used the verified 0.4.28 x64 Linux seed (SHA-256 `aa745a5c199ed656c109e4dc41fb6d251168a2a8b29cbc4eab0aae382271665c`) to bootstrap [5606f94](https://github.com/josihosi/ftlc/commit/5606f94974204ba6f4695343356701784e6c7a5b) (binary SHA-256 `d8160a65c04d464c88c077957fcde90289f6e7dd68405267a6f8f0db75b7b605`). That compiler then built 0795237. The two uncached stages of 0795237 both hashed to `c6f34fd942783eed78ceaa34b4b786ac0d080432675863698c522a60a2a6f177`. This revision includes fixes for mixed C and C++ linkage and the lifetime of range-for conversion temporaries.
* Place [zlib 1.3.1](https://github.com/madler/zlib/releases/download/v1.3.1/zlib-1.3.1.tar.gz) and [ncurses 6.5](https://ftp.gnu.org/gnu/ncurses/ncurses-6.5.tar.gz) in the same archive directory. The dependency script verifies both SHA-256 values before extraction. It uses GCC for kernel header macros and g++ for ncurses configuration. FTLC builds the linked C libraries.

## Build

Run from the root of a fresh checkout. Set the paths for your workspace. The dependency directory must be new.

```bash
export FTLC=/opt/ftlc/build/stage1
export FTLC_DEPS=/tmp/caol-ftlc-deps
root=$PWD
(cd /opt/archives && bash "$root/build-scripts/ftlc-deps.sh")
bash build-scripts/ftlc-terminal.sh
```

The Makefile overlay feeds FTLC the game's C++ sources alongside the FTLC-built third-party and allocator C objects. Two coordinate-heavy sources come first because lookup is order-dependent in this compiler. For the conventional two-step Make target, pass `cataclysm` to the same script. Both paths use the terminal release configuration with tiles, sound, translations, tests and precompiled headers off. Both write `cataclysm` in the checkout. The default target always invokes the whole-program compiler. Time that step separately from dependency preparation.

FTLC's layout suggestions and discarded-result warnings remain visible but are nonfatal. On the final whole-program target only, FTLC's unused-function warning is also nonfatal. It flags functions with no reachable caller in this executable, including those reached through `bandit_dry_run::evaluate` by `tests/bandit_playback.cpp`. The terminal executable excludes the test driver. Keep the warning visible and check its output when changing game code. Other project warning settings remain in force. The Linux diagnostic adapter uses x86-64 frame pointers and the existing addr2line path. Optimizations can omit inlined calls. Test with disposable data and check the program's exit status at each step.

```bash
# Keep the stock data and gfx directories in the checkout.
# In this Debian container the terminal database is under /lib/terminfo.
export TERM=xterm-256color TERMINFO=/lib/terminfo
./cataclysm --version
./cataclysm --help
./cataclysm --userdir "$(mktemp -d)/" --check-mods dda
```

A successful object pass does not establish a successful link, startup, data validation or gameplay. This is a development branch. Keep speed comparisons tied to the same source, settings, CPU limit and successful workload.
