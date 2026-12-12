<!-- START doctoc generated TOC please keep comment here to allow auto update -->
<!-- DON'T EDIT THIS SECTION, INSTEAD RE-RUN doctoc TO UPDATE -->
*Contents*

- [Developer Tooling](#developer-tooling)
  - [Pre-commit hook](#pre-commit-hook)
  - [Code style (astyle)](#code-style-astyle)
      - [Instruction:](#instruction)
  - [JSON style](#json-style)
  - [Local changed-source checks](#local-changed-source-checks)
  - [ctags](#ctags)
  - [clang-tidy](#clang-tidy)
    - [Custom clang-tidy plugin](#custom-clang-tidy-plugin)
      - [Extreme tl;dr for Ubuntu Focal (including WSL)](#extreme-tldr-for-ubuntu-focal-including-wsl)
      - [Ubuntu Focal](#ubuntu-focal)
      - [Other Linux distributions](#other-linux-distributions)
      - [Windows](#windows)
        - [Build LLVM](#build-llvm)
        - [Build clang-tidy with custom checks](#build-clang-tidy-with-custom-checks)
        - [(Optional) Test custom checks work](#optional-test-custom-checks-work)
      - [Run custom-built clang-tidy on your code](#run-custom-built-clang-tidy-on-your-code)
      - [Windows MinGW-w64](#windows-mingw-w64)
        - [Build LLVM](#build-llvm-1)
        - [Build clang-tidy with custom checks](#build-clang-tidy-with-custom-checks-1)
  - [include-what-you-use](#include-what-you-use)
  - [Python and pyvips on Windows](#python-and-pyvips-on-windows)

<!-- END doctoc generated TOC please keep comment here to allow auto update -->

# Developer Tooling

## Pre-commit hook

If you have all the relevant tools installed, you can have git automatically
check the style of code and json by adding these commands to your git
pre-commit hook (typically at `.git/hooks/pre-commit`):

```BASH
git diff --cached --name-only -z HEAD | grep -z 'data/.*\.json' | \
    xargs -r -0 -L 1 ./tools/format/json_formatter.[ce]* || exit 1

make astyle-check || exit 1
```

More details below on how to make these work and other ways to invoke these tools.

## Code style (astyle)

Automatic formatting of source code is performed by [Artistic Style](http://astyle.sourceforge.net/).

If you have both `make` and `astyle` installed then this can be done with:

```BASH
make astyle
```

If you have only `astyle` then use:

```BASH
astyle --options=.astylerc --recursive src/*.cpp,*.h tests/*.cpp,*.h
```

On Windows, there is an [AStyle extension for Visual Studio 2019](https://github.com/lukamicoder/astyle-extension) with an unmerged update for [Visual Studio 2022](https://github.com/lukamicoder/astyle-extension/pull/21).

#### Instruction:

1. Install aforementioned extension to Visual Studio IDE.

2. Go to `Tools` - `Options` - `AStyle Formatter` - `General`.

3. Import `https://raw.githubusercontent.com/CleverRaven/Cataclysm-DDA/master/msvc-full-features/AStyleExtension-Cataclysm-DDA.cfg` on `Export/Import` tab using `Import` button:

![image](https://user-images.githubusercontent.com/16213433/54817923-1d85c200-4ca9-11e9-95ac-e1f84394429b.png)

4. After import is successful you can see imported rules on `C/C++` tab:

![image](https://user-images.githubusercontent.com/16213433/54817974-427a3500-4ca9-11e9-8179-84b19cc25c0f.png)

5. Close `Options` menu, open file to be astyled and use `Format Document (Astyle)` or `Format Selection (Astyle)` commands from `Edit` - `Advanced` menu.

![image](https://user-images.githubusercontent.com/16213433/54818041-68073e80-4ca9-11e9-8e1f-a1996fd4ee75.png)

*Note:* You can also configure keybindings for aforementioned commands in `Tools` - `Options` - `Environment` - `Keybindings` menu:

![image](https://user-images.githubusercontent.com/16213433/54818153-aac91680-4ca9-11e9-80e6-51e243b2b33b.png)

## JSON style

See the [JSON style guide](../JSON/JSON_STYLE.md).

## Local changed-source checks

Daily CAOL checks run on the Mac mini or in a developer checkout; no push is
needed. From the repository root:

```sh
make local-ci                          # unstaged/staged changes + new files
make local-ci BASE=origin/dev          # compare a whole branch
bash build-scripts/local-ci.sh src/do_turn.cpp data/core/tips.json
make local-ci TEST_FILTER='[scout_observation]'  # build and run selected native tests too
```

The command runs changed-file AStyle, Flake8, JSON syntax and native game-data
formatting, scenario lint, and the existing clang-tidy rules. It also runs the
checker unit tests and all existing custom lint fixtures, including costly map
reads, stalker and horde observation, and shared roster checks. Cost diagnostics remain
advisory where they were advisory before. It reports skipped file types and
incomplete C++ coverage; it does not report unscanned headers as checked. The
native test filter is optional because the first test-binary build takes longer.
It runs in a disposable user directory and does not use a personal save.

### Mac mini setup

Use an isolated, reusable build directory. This headless configuration does
not need the SDL shader tools; sound-enabled release builds are separate.
Install LLVM 22, CMake, Ninja, and ncurses if not already present.

```sh
llvm="$(brew --prefix llvm@22)"
ncurses="$(brew --prefix ncurses)"
python3 -m venv build/local-venv
build/local-venv/bin/pip install -r requirements-lint.txt 'lit==18.1.8'
cmake -S . -B build/local-ci -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_EXPORT_COMPILE_COMMANDS=ON -DTILES=OFF -DSOUND=OFF -DCURSES=ON \
  -DLOCALIZE=OFF -DJSON_FORMAT=ON -DCATA_CLANG_TIDY_PLUGIN=ON \
  "-DCMAKE_PREFIX_PATH=$llvm;$ncurses" "-DCURSES_INCLUDE_PATH=$ncurses/include"
cmake --build build/local-ci --target CataAnalyzerPlugin json_formatter
```

Place the pinned AStyle 3.1 binary on PATH, or in `build/local-tools/bin`.
Do not use a different Homebrew AStyle version for this check. If needed, build
3.1 from the [Ubuntu source archive](https://archive.ubuntu.com/ubuntu/pool/universe/a/astyle/astyle_3.1.orig.tar.gz)
(SHA-256 `cbcc4cf996294534bb56f025d6f199ebfde81aa4c271ccbd5ee1c1a3192745d7`)
with `make -C astyle/build/clang` after extraction. The local wrapper finds the
Homebrew LLVM 22 binaries and the matching plugin in the configured build.
Rebuild the plugin target after editing its C++ rules. See the metadata section
below for the existing header fan-out workflow.

### GitHub builds

Push development to `dev` for mirroring and the quick qualification checks.
The broad platform matrices remain available for diagnosis. Scheduled checks
compare recent dev changes with v3.0.1. Use the existing **Experimental
Release** workflow on `master` with `target_branch=master` and the full
`rehearsal_sha`. Only a manual dispatch builds the stable packages. Review
the **Master release verdict** and obtain explicit approval before promoting
the exact verified artifacts. Follow the [release guide](../../tools/release_qualification/README.md)
for the command, evidence, approval digest and reproduction steps.

For just the changed-source checks without the test fixtures:

```sh
python3 tools/check_changed_source.py
```

It checks tracked changes against `HEAD` plus untracked, non-ignored files. Use
`--base <ref>` to compare with another Git ref, or `--files path ...` to select
specific changed paths. C and C++ files receive a dry-run AStyle check and,
when the existing generated include scan, compile database, LLVM 22 tool, and
project plugin are available, clang-tidy on affected translation units.
The default Git-diff route passes changed C/C++ line ranges to clang-tidy's
`--line-filter`; untracked source files are checked across their full contents.
clang-tidy still analyzes each selected translation unit.
The advisory `cata-tinymap-load` reports direct calls to `tinymap::load`.
To list existing sites in a translation unit, run the check without a diff filter:

```sh
clang-tidy -p build --load=build/tools/clang-tidy-plugin/libCataAnalyzerPlugin.so \
    --checks='-*,cata-tinymap-load' src/do_turn.cpp
```

The warning identifies a possible terrain read, generation or update. Measure
the call in its workload to determine its frequency and cost.

Changed Python files go to Flake8. JSON declarations under
`tools/openclaw_harness/scenarios/` go to the existing read-only declaration
linter.

Install the same Python lint versions used by CI into a virtual environment:

```sh
python3 -m venv /tmp/caol-lint
/tmp/caol-lint/bin/python -m pip install -r requirements-lint.txt
PATH="/tmp/caol-lint/bin:$PATH" python3 tools/check_changed_source.py --files tools/check_changed_source.py
PATH="/tmp/caol-lint/bin:$PATH" make python-check
```

The first command checks selected files; `make python-check` scans the wider
source tree as CI does. Both require the pinned Flake8 version. The shared
configuration checks syntax and I/O errors, duplicate keys, invalid control
flow, and undefined names; it does not impose a repository-wide Python style
rewrite. Generated, runtime, dependency and task-output directories are
excluded. Fix ordinary findings in the worker's edit/check/rerun loop.

AStyle runs only when the installed version matches CI's pinned 3.1; other
versions are reported as incomplete before formatting analysis. The formatter
uses dry-run mode and never rewrites source. The command does not build or
refresh C++ analysis artifacts. Missing dependency scans, compile metadata,
plugin, or analysis tools are reported as incomplete coverage. Existing dependency scans
are checked against changed file timestamps; a scan that predates a changed C++
input is reported as stale. The make rules key `.inc` scans to translation-unit
files, so a changed header can require an explicit refresh. The existing `make
includes`/clang-tidy preparation route can create or refresh those artifacts;
coordinate with the current build/cache owner before running it. For an
existing custom analysis cache, set `CATA_BUILD_DIR`; the entry point passes
that same path to clang-tidy's `-p` option and the existing wrapper. When cached
clang-tidy inputs are usable, its existing wrapper writes profiling traces in a
temporary directory that is removed after analysis. Every changed C++ path must
appear in the existing include map; if any changed input is unmapped, coverage
is incomplete even when other changed inputs select translation units. The
line-based dependency selector also reports newline-containing paths as
unsupported instead of treating them as complete. Freshness uses the actual
`.inc` paths associated with affected translation units, including tile object
scans under `obj/tiles`. If multiple layouts resolve to the same translation
unit, every layout scan is checked—even when only one scan maps the changed
header—so an ambiguous stale layout keeps coverage incomplete.
When an existing compile database is available for a changed header, the
checker also compares its in-repository, non-third-party C and C++ translation
units with the dependency scans. Any active translation unit missing a scan
makes header coverage incomplete, since the available maps cannot establish whether
that unit includes the changed header. The Make compile database does not
include the direct-link utility sources (`tools/format`, `src/chkjson`, and
`tools/save/zzip_main.cpp`) or the standalone clang-tidy plugin CMake target.
The checker reports these known omissions and keeps affected-header coverage
incomplete while any are absent. A source-only check still analyzes its selected
translation unit, but does not claim repository-wide or header-wide coverage.
The existing include-map parser derives translation-unit paths by replacing
`.inc` with `.cpp`; the checker resolves a matching `.c` source when the `.cpp`
path does not exist. Missing parser-visible maps still make coverage incomplete.

For the default Git-diff route, clang-tidy findings are deduplicated by
file/line/rule/message across affected translation units and summarized in the
terminal. The complete output produced by the filtered clang-tidy invocations
is saved to a temporary log path printed by the checker. Remove that log after
inspection. Explicit `--files` checks retain the full per-translation-unit
output for focused reviews.

### macOS clang-tidy metadata

The local clang-tidy wrapper uses LLVM 22 and the custom plugin. On macOS, keep
the project's 10.15 deployment target and make the Apple SDK's libc++ search
explicit in the compile database: Homebrew LLVM 22 otherwise selects its bundled
libc++, which warns that deployments below 11.0 are unsupported. `-isysroot`
alone does not change that bundled-header selection. The following uses Apple
Clang with the installed SDK, generates commands for explicit object targets
only, and then creates the existing include maps. It avoids the root `all`
target, whose dry-run includes recursive and linker recipes. Run from the
repository root with GNU Make and `compiledb` installed:

```bash
set -euo pipefail
repo=$PWD
sdk=$(xcrun --sdk macosx --show-sdk-path)
make_args=(
    RELEASE=1 TILES=0 SOUND=0 ASTYLE=0 PCH=0 CCACHE=0 NATIVE=osx
    CLANG=/usr/bin/clang++ CXX=/usr/bin/clang++
    "OTHERS=-isysroot $sdk -nostdinc++ -isystem $sdk/usr/include/c++/v1"
)
app_objects=()
for source in src/*.cpp src/third-party/flatbuffers/*.cpp \
              src/third-party/fmt/*.cc src/third-party/imgui/*.cpp \
              src/third-party/imtui/*.cpp src/cata_allocator_c.c \
              src/third-party/zstd/common/*.c src/third-party/zstd/compress/*.c \
              src/third-party/zstd/decompress/*.c; do
    relative=${source#src/}
    app_objects+=("obj/${relative%.*}.o")
done
compiledb --no-build --output "$repo/build/compile_commands.json" --overwrite make \
    -o version -o src/version.h -o prefix -o src/prefix.h \
    "${make_args[@]}" "${app_objects[@]}"

test_objects=()
for source in tests/*.cpp; do
    relative=${source#tests/}
    test_objects+=("obj/${relative%.cpp}.o")
done
( cd tests && compiledb --no-build --output "$repo/build/compile_commands.json" make \
    "${make_args[@]}" "${test_objects[@]}" )

# Scan headers only; these rules preprocess to /dev/null and write .inc maps.
# Suppress Make's forced version/prefix generation while refreshing the scans.
make -B -j1 -o version -o version-force -o src/version.h \
    -o prefix -o src/prefix.h includes "${make_args[@]}"
```

On GNU Make 3.81, run the test database command from `tests/` as shown; its
backtick-form directory messages are not understood by `compiledb` when
invoked with `make -C tests`. `-B` refreshes every include map for the selected
source set. The `-o` options mark the forced version and prefix targets old so
the metadata refresh does not regenerate `src/version.h` or `src/prefix.h`.
Verify the dry-run has only preprocessor recipes before running this command.
This is the heavier metadata step, separate from an ordinary
changed-source check; it runs one preprocessor at a time and does not compile
objects or link the game/tests. The existing Make scan recipes use `-Wno-error`
only for preprocessing so diagnostics do not block map output. clang-tidy still
runs with the project configuration and strict diagnostics. Keep the CDB and
include maps bound to the same source/configuration set, and rerun this
preparation after source/header changes before using header coverage. The
checker prints the represented TU count, map availability, and known omissions
on each C++ invocation.

If an isolated LLVM 22 executable is not named `clang-tidy-22`, set
`CATA_CLANG_TIDY` to its executable path; the checker still requires its
reported LLVM major version to be 22. `CATA_CLANG_TIDY_PLUGIN` can point at a
matching plugin module outside the default
`$CATA_BUILD_DIR/tools/clang-tidy-plugin/libCataAnalyzerPlugin.so` location.
The wrapper loads the module with clang-tidy's `--load` option. Keep the plugin
and compilation database built against the same LLVM installation.

Exit status `0` means all selected checks ran and passed, `1` means a selected
check found a problem, and `2` means coverage is incomplete or setup could not
be established. Unclassified changed paths are listed, receive no lint check,
and make the result incomplete. `.build`, build, userdata, generated, log, and
proof paths are excluded from traversal. Output includes exact files and
diagnostics available from the underlying tools. This local check does not
establish runtime behavior such as gameplay, custody, or liveness invariants.

## ctags

In addition to the usual means of creating a `tags` file via e.g. [`ctags`](http://ctags.sourceforge.net/), we provide `tools/json_tools/cddatags.py` to augment a `tags` file with locations of definitions taken from CDDA's JSON data.  `cddatags.py` is designed to safely update a tags file containing source code tags, so if you want both types of tags in your `tags` file then you can run `ctags -R . && tools/json_tools/cddatags.py`.  Alternatively, there is a rule in the `Makefile` to do this for you; just run `make ctags` or `make etags`.


## clang-tidy

Cataclysm has a [clang-tidy configuration file](../../.clang-tidy) and if you have
`clang-tidy` available you can run it to perform static analysis of the
codebase.  CI runs `clang-tidy` from LLVM 22 (Ubuntu apt.llvm.org build),
so for the most consistent results that is still the recommended baseline.
The build scripts also accept `LLVM_VERSION=19|20|21|22` (and `LLVM_PREFIX`
for non-Ubuntu install layouts) so the same workflow works against newer
toolchains; preemptive `.clang-tidy` disables keep newer-version noise out
of the way.

To run it, you have a few options.

* `clang-tidy` ships with a wrapper script `run-clang-tidy.py`.

* Use CMake's built-in support by adding `-DCMAKE_CXX_CLANG_TIDY=clang-tidy`
  or similar, pointing it to your chosen clang-tidy version.

* To run `clang-tidy` directly try something like
```sh
grep '"file": "' build/compile_commands.json | \
    sed "s+.*$PWD/++;s+\"$++" | \
    egrep '.' | \
    xargs -P 9 -n 1 clang-tidy -quiet
```
To focus on a subset of files add their names into the `egrep` regex in the
middle of the command-line.

### Custom clang-tidy plugin

We have written our own clang-tidy checks in a custom plugin.  Unfortunately,
`clang-tidy` as distributed by LLVM doesn't support plugins, so making this
work requires some extra steps.

#### Ubuntu 24.04: LLVM 22
CI installs LLVM 22 from apt.llvm.org. The following commands set up the same
tool major and run the existing build and analysis scripts; install this
project's normal build dependencies first. The run script selects affected
files when `files_changed` is present and otherwise analyzes all sources.
```sh
wget -O llvm.sh https://apt.llvm.org/llvm.sh
chmod +x llvm.sh
sudo ./llvm.sh 22 all
sudo apt-get install -y python3-venv ninja-build cmake ccache jq gettext
python3 -m venv /tmp/caol-tidy-venv
/tmp/caol-tidy-venv/bin/pip install compiledb 'lit==18.1.8'
export PATH="/tmp/caol-tidy-venv/bin:$PATH"
LLVM_VERSION=22 COMPILER=clang++-22 CATA_CLANG_TIDY=clang-tidy-22 TILES=1 LOCALIZE=0 ./build-scripts/clang-tidy-build.sh
LLVM_VERSION=22 COMPILER=clang++-22 CATA_CLANG_TIDY=clang-tidy-22 TILES=1 LOCALIZE=0 ./build-scripts/clang-tidy-run.sh
```

To target another toolchain set `LLVM_VERSION` (and optionally `LLVM_PREFIX`)
along with the matching `CATA_CLANG_TIDY` executable, e.g.

```sh
LLVM_VERSION=21 COMPILER=clang++-21 CATA_CLANG_TIDY=clang-tidy-21 \
    TILES=1 LOCALIZE=0 ./build-scripts/clang-tidy-build.sh
```

The build directory can be overridden with `CATA_BUILD_DIR` (default `build`),
which is honoured by `clang-tidy-build.sh`, `clang-tidy-run.sh`,
`clang-tidy-wrapper.sh`, `tools/repeat_clang_tidy.sh`, and
`tools/llama/clang_tidy.sh`.

#### Ubuntu Focal: historical LLVM 18 example

For an older LLVM 18 setup, add the LLVM 18 Focal source [listed
here](https://apt.llvm.org/) to your `sources.list`, install the needed packages (`clang-18
libclang-18-dev llvm-18-dev llvm-18-tools`), and build Cataclysm with CMake,
adding `-DCATA_CLANG_TIDY_PLUGIN=ON`. This historical configuration does not
match current CI.

[apt.llvm.org](https://apt.llvm.org) also has an automated install script.

#### Other Linux distributions

On other distributions you will probably need to build `clang-tidy` yourself.
* Expect this process to take about 80GB of disk space.
* Check out the `llvm` project, release 18 branch, with e.g.
  `git clone --branch release/18.x --depth 1 https://github.com/llvm/llvm-project.git llvm-18`.
* Enter the newly cloned repo `cd llvm-18`.
* Patch in plugin support for `clang-tidy` using [this
  patch](https://github.com/jbytheway/clang-tidy-plugin-support/blob/master/plugin-support.patch).
  `curl https://raw.githubusercontent.com/jbytheway/clang-tidy-plugin-support/master/plugin-support.patch | patch -p1`
* Configure LLVM using CMake, including the
  `-DCMAKE_EXE_LINKER_FLAGS="-rdynamic"` option.  Some additional options below
  are simply to reduce the amount of stuff that gets built.  These might nee to
  be adjusted to your situation (e.g. if you're on another architecture then
  choose that target instead of X86).
  ```sh
  mkdir build
  cd build
  cmake \
    -DCMAKE_BUILD_TYPE=RelWithDebInfo \
    -DCMAKE_EXE_LINKER_FLAGS="-rdynamic" \
    -DLLVM_TARGETS_TO_BUILD=X86 \
    -DLLVM_INCLUDE_TESTS=OFF \
    -DLLVM_ENABLE_PROJECTS='clang;clang-tools-extra;compiler-rt' \
    ../llvm
  ```
* Build LLVM `make -j$(nproc)`.  This can take a long time (maybe 6 core-hours
  or more).
* Add the `build/bin` directory to your path so that `clang-tidy` and
  `FileCheck` are found from there.

Then you can use your locally built `clang-tidy` to compile Cataclysm.  You'll
need to use the CMake version of the Cataclysm build rather than the `Makefile`
build.  Add the following CMake options:
```sh
-DCATA_CLANG_TIDY_PLUGIN=ON
-DCATA_CLANG_TIDY_INCLUDE_DIR="$llvm_dir/clang-tools-extra/clang-tidy"
-DCATA_CHECK_CLANG_TIDY="$llvm_dir/clang-tools-extra/test/clang-tidy/check_clang_tidy.py"
```
where `$llvm_dir` is the location of your LLVM source directory.

To run `clang-tidy` with this plugin enabled add the
`'-plugins=$build_dir/tools/clang-tidy-plugin/libCataAnalyzerPlugin.so'` option
to your `clang-tidy` command line.

If you wish to run the tests for the custom clang-tidy plugin you will also
need `lit`.  This will be built as part of LLVM, or you can install it via
`pip` or your local package manager if you prefer.

Then, assuming `build` is your Cataclysm build directory, you can run the tests
with
```sh
lit -v build/tools/clang-tidy-plugin/test
```

#### Windows

If you just want to run the default clang-tidy checks, and skip the cata-specific ones, the easiest way is probably to install Clang Power Tools visual studio extension (in the `Extensions` > `Manage extensions..` menu).

Otherwise it is probably faster and easier to install WSL and follow the steps described above in [Extreme tl;dr for Ubuntu Focal (including WSL)](<#extreme-tldr-for-ubuntu-focal-including-wsl>). However building on windows is still possible.

You will need:
- windows powershell console
- Git
- CMake
- Python
- A working C++ compiler that can be run from the windows console, such as MSBuild (aka "Visual Studio Build Tools"; it's part of Visual Studio, but can also be obtained without VS from [this link](https://visualstudio.microsoft.com/downloads/?q=build+tools) (scroll down)) or standalone clang or gcc
  - notably, you *can't* use the one provided by msys2/mingw for this (or, well, you can, but you are on your own then)
  - (optionall) specifically clang compiler. Can often be downloaded from llvm github https://github.com/llvm/llvm-project/releases . If you don't have one, you can build clang from source with the instructions below
- Ninja build system
- (for running tests) GNU core utilities or an msys2 install (specifically we just need the `diff` tool).
- vcpkg

There are compromises, and you can make do with a different set of tools, but these are what this doc will use.

The rough outline of the process is:
- Obtain a working set of LLVM libraries
- Build clang-tidy with custom checks
- (optional) Test that the checks work
- Run the custom clang-tidy

##### Build LLVM

First of all you would need a working LLVM. You *might* be able to [download it](https://github.com/llvm/llvm-project/releases) from llvm-project github (look for file named something like `clang+llvm-19.1.5-x86_64-pc-windows-msvc.tar.xz`), and it *might* work, but there is no guarantee. I suggest you try it, and skip to the next section. If it works for you - great! You just saved yourself several hours of building it from source, if not - read on.

Ideally you should try to match the llvm version you download with the one that we build the CI against, as different versions yield slightly different results. And also there is no stability promise so that the checks that compile against llvm-17 might stop doing so in llvm-20.
At the time of writing we are building against llvm-17, if you are reading this in the future, check [the CI definition](https://github.com/CleverRaven/Cataclysm-DDA/blob/master/.github/workflows/clang-tidy.yml) to know what's current.


The instruction for building LLVM can be found at https://clang.llvm.org/get_started.html, but duplicating here with some emphasis.

Clone the LLVM repo from https://github.com/llvm/llvm-project.git and checkout the appropriate branch.
The LLVM repo is pretty big so it's recommended to fetch just the commit you want to build at:

```ps1
git clone --depth=1 --branch=release/17.x https://github.com/llvm/llvm-project.git
```

The first step to build the code is to run CMake to generate the makefile.
On the root dir of LLVM, run the following script.
Make sure CMake and python are on the path.

```ps1
# for visual studio
mkdir -p build
cd build
cmake `
    -G "Visual Studio 16 2019" `
    -DLLVM_ENABLE_PROJECTS='clang;clang-tools-extra;lld' `
    -DLLVM_TARGETS_TO_BUILD='X86' `
    ../llvm

# for non-visual studio
mkdir -p build
cd build
cmake `
    -G "Ninja" `
    -DLLVM_ENABLE_PROJECTS='clang;clang-tools-extra;lld' `
    -DCMAKE_BUILD_TYPE=RelWithDebInfo `
    -DLLVM_TARGETS_TO_BUILD='X86' `
    -DCMAKE_EXPORT_COMPILE_COMMANDS=ON `
    -DLLVM_HOST_TRIPLE=x86_64 `
    ../llvm
```

If you're using a non-msvc compiler you either need its containing folder on your `PATH`, specify said containing folder in `-DCMAKE_PROGRAM_PATH=<your/path/here>` or specify the full path to the binary in `-DCMAKE_C_COMPILER` as the error message should suggest. Same goes for ninja and python.


Now that we have the build files, we can actually build it by running:

```ps1
# for Visual Studio / MSBuild
cmake --build . --target=clang-tidy --target=clangTidyMain --target=FileCheck   --config=RelWithDebInfo
# for ninja
cmake --build . --target=clang-tidy --target=clangTidyMain --target=FileCheck   --parallel 4
```

If you don't have clang already, add a `--target=clang --target=llvm-rc --target=lld --target=llvm-objdump` to the command line above.
Remove `--target=FileCheck` if you don't intend to test custom checks.
LLVM is a behemoth so it will take several hours to finish while using 100% of your CPU, even when building only just clang-tidy. Consider stepping out and doing something productive while it's running. (On my machine it took 2h30m to build clang-tidy itself, and 2h to build the other tools afterwards).

Now, if you wanted to make things super smooth going forward, you could build all the targets (not just the select few) and then bundle the built llvm to some nice place via
```ps1
cmake --build . --config=RelWithDebInfo # no target specification
cmake --install --prefix=<some-path-here> .
```
That *might* even only add an hour or so to the total time? Your call whether it's worth it.


##### Build clang-tidy with custom checks

After building clang-tidy as a library from the LLVM source, the next step is to
build clang-tidy as an executable, with the custom checks from the CDDA source.

We will need to run a cmake with lots of arguments, and it gets unwieldy on the command line. So create `CMakeUserPresets.json` file at the root of cataclysm project with the following contents, replacing the paths in `<>` as appropriate:

```jsonc
{
  "version": 2,
  "cmakeMinimumRequired": {
    "major": 3,
    "minor": 20,
    "patch": 0
  },
  "configurePresets": [
    {
      "name": "cata-clang-tidy",
      "generator": "Ninja",
      "binaryDir": "${sourceDir}/out/build/${presetName}/",
      "environment":{
        "MY_LLVM_INSTALL_DIR": "<C:/path/to/installed-llvm>",
        "VCPKG_ROOT": "<C:/path/to/your/vcpkg>"
      },
      "cacheVariables": {
        "CATA_CLANG_TIDY_INCLUDE_DIR": "<C:/path/to/llvm-source>/clang-tools-extra/",
        "CMAKE_PROGRAM_PATH": "<see-below>",


        "LLVM_DIR": "$env{MY_LLVM_INSTALL_DIR}/lib/cmake/llvm",
        "Clang_DIR": "$env{MY_LLVM_INSTALL_DIR}/lib/cmake/clang",
        "CMAKE_BUILD_TYPE": "RelWithDebInfo",
        "CATA_CHECK_CLANG_TIDY": "python ${sourceDir}/tools/clang-tidy-plugin/test/check_clang_tidy.py -clang-tidy-binary=${sourceDir}/out/build/${presetName}/tools/clang-tidy-plugin/CataAnalyzer.exe",
        "CMAKE_EXPORT_COMPILE_COMMANDS": true,
        "CATA_CLANG_TIDY_EXECUTABLE": true,

        "VCPKG_MANIFEST_DIR": "${sourceDir}/msvc-full-features",
        "CMAKE_TOOLCHAIN_FILE": "$env{VCPKG_ROOT}/scripts/buildsystems/vcpkg.cmake",
        "TILES": true, "SOUND": true, "BACKTRACE": true,
        "LOCALIZE": true,
        "GETTEXT_MSGFMT_BINARY": "cat"
      }
    }
  ]
}
```

If you downloaded the packaged llvm archive, or `install`ed it yourself, then `<C:/path/to/installed-llvm>` would point to that. Otherwise it would be `<C:/path/to/llvm-source>/build`.
If you have a packaged version, you can omit `"Clang_DIR"` and  `"CATA_CLANG_TIDY_INCLUDE_DIR"`
If you don't intend to run tests in the next step - skip `"CATA_CHECK_CLANG_TIDY"`.
Adjust `"TILES"`, `"SOUND"`, `"BACKTRACE"` and `"LOCALIZE"` as you would for building the game normally, although it is strongly suggested to keep `"LOCALIZE": true` to avoid excessive translation-related false-positives.
`CMAKE_PROGRAM_PATH` should contain the list of directories that hold compiler binaries that are not already in your PATH env variable. I.e. if you have a packaged llvm, set `CMAKE_PROGRAM_PATH` to `<C:/path/to/installed-llvm>/bin/`; otherwise set it to `<C:/path/to/llvm-source>/build/RelWithDebInfo/bin/`. You can add Ninja and python to this list (semicolon-separated).


Run cmake to generate build files under `.\out\build\cata-clang-tidy\`:
```ps1
cmake --preset=cata-clang-tidy
```
(If you adjust the configuration, and then rerun the command but the changes don't seem to be picked up, add a `--fresh` argument)

And then build it
```ps1
cmake --build  .\out\build\cata-clang-tidy\ --target=CataAnalyzer
```

Finally, confirm that you do, in fact, have the cata-specific checks:
```ps1
> .\out\build\cata-clang-tidy\tools\clang-tidy-plugin\CataAnalyzer.exe '--checks=-*,cata-*' --list-checks
Enabled checks:
    cata-almost-never-auto
    cata-assert
    cata-avoid-alternative-tokens
    cata-combine-locals-into-point
    cata-determinism
    cata-header-guard
    cata-json-translation-input
    cata-large-inline-function
    cata-large-stack-object
    cata-no-long
    cata-no-static-translation
    cata-ot-match
    cata-point-initialization
    cata-redundant-parentheses
    cata-serialize
    cata-simplify-point-constructors
    cata-static-declarations
    cata-static-initialization-order
    cata-static-int_id-constants
    cata-static-string_id-constants
    cata-test-filename
    cata-tests-must-restore-global-state
    cata-text-style
    cata-translate-string-literal
    cata-translations-in-debug-messages
    cata-u8-path
    cata-unit-overflow
    cata-unsequenced-calls
    cata-unused-statics
    cata-use-localized-sorting
    cata-use-mdarray
    cata-use-named-point-constants
    cata-use-point-apis
    cata-use-point-arithmetic
    cata-use-string_view
    cata-utf8-no-to-lower-to-upper
    cata-xy
```

##### (Optional) Test custom checks work

LLVM folks seem to never excercise their test driver in windows console, so it has been broken since 2022 and needs a small patch to work.

```ps1
cd <path-to-llvm-source>
git apply -v --ignore-whitespace <path-to-cata-source>\tools\clang-tidy-plugin\lit-win-console-llvm-17.patch
```

You will need to have `FileCheck` (distributed with LLVM or self-built in the above step) and `diff` (either downloaded as part of [GnuWin32 tools](https://getgnuwin32.sourceforge.net/), or if you have msys2 installed then you can find it in `<path-to-msys2>\usr\bin\`) in your PATH:
```ps1
$env:PATH += ';<C:\path\to\installed-llvm>\bin\;<C:\msys2>\usr\bin'
```
Note the leading `;`

Once you have that, run the test suite
```ps1
cd <path-to-cata-source>
python <path-to-llvm-source>\llvm\utils\lit\lit.py -v .\out\build\cata-clang-tidy\tools\clang-tidy-plugin\test
```

#### Run custom-built clang-tidy on your code

Now you should have a clang-tidy binary at  `.\out\build\cata-clang-tidy\tools\clang-tidy-plugin\CataAnalyzer.exe` (which you can move to a more convenient place)
and (as long as you passed `CMAKE_EXPORT_COMPILE_COMMANDS`) a compilation database at `.\out\build\cata-clang-tidy\compile_commands.json`

You can now run clang-tidy on a file of your choosing as
```ps1
CataAnalyzer.exe -p .\out\build\cata-clang-tidy\ --header-filter='nothing'  src\ascii_art.cpp
```


#### Windows MinGW-w64

(This section appears to be out of date, but is preserved for historical reasons, in case someone wishes to revive it)

##### Build LLVM

It is probably faster and easier to install WSL and follow the steps described above in [Extreme tl;dr for Ubuntu Focal (including WSL)](<#extreme-tldr-for-ubuntu-focal-including-wsl>).

To build LLVM natively on Windows, you'll first need to get some tools installed.
- Cmake
- Python 3
- MinGW-w64 (other compilers may or may not work. Clang itself does not seem to be
building LLVM on Windows correctly.)
- A shell environment

After the tools are installed, a patch still needs to be applied before building
LLVM, since `clang-tidy` as distributed by LLVM doesn't support plugins.

First, clone the LLVM repo from, for example, [the official github repo](https://github.com/llvm/llvm-project.git).
Checkout the `release/18.x` branch, since that's what our patch was based on.

On Windows, in addition to applying `plugin-support.patch` mentioned in the previous section, you
should also apply
[`clang-tidy-scripts.patch`](https://github.com/jbytheway/clang-tidy-plugin-support/blob/master/clang-tidy-scripts.patch)
so you can run the lit test with the custom clang-tidy executable and let
clang-tidy apply suggestions automatically.

After the patch is applied, you can then build the LLVM code. Unfortunately, it
seems that clang itself cannot correctly compile the LLVM code on Windows (gives
some sort of relocation error). Luckily, MinGW-w64 can be used instead to compile
the code.

The first step to build the code is to run CMake to generate the makefile. On
the root dir of LLVM, run the following script (substitute values inside `<>`
with the actual paths). Make sure CMake, python, and MinGW-w64 are on the path.

```sh
mkdir -p build
cd build
cmake \
    -DCMAKE_MAKE_PROGRAM="<mingw-w64-root>/bin/mingw32-make" \
    -G "MSYS Makefiles" \
    -DLLVM_ENABLE_PROJECTS='clang;clang-tools-extra' \
    -DCMAKE_BUILD_TYPE=MinSizeRel \
    -DLLVM_TARGETS_TO_BUILD='X86' \
    -DCMAKE_EXPORT_COMPILE_COMMANDS=ON \
    ../llvm
```

The next step is to call `make` to actually build clang-tidy as a library.
When using MinGW-w64 to build, you should call `mingw32-make` instead.
Also, because `FileCheck` is not shipped with Windows, you'll also need to build
it yourself using LLVM sources by adding the `FileCheck` target to the make command.

```sh
mkdir -p build
cd build
mingw32-make -j4 clang-tidy clangTidyMain FileCheck
```

Here `clang-tidy` is only added to trigger the building of several targets that
are needed to build our custom clang-tidy executable later.

##### Build clang-tidy with custom checks

After building clang-tidy as a library from the LLVM source, the next step is to
build clang-tidy as an executable, with the custom checks from the CDDA source.

In this step, the following tools are required.
- Python 3
- CMake
- MinGW-w64
- FileCheck (built from the LLVM source)
- A shell environment

You also need to install yaml for python 3 to work. Download the `.whl` installer
corresponding to your python version from [here](https://pyyaml.org/wiki/PyYAML)
and execute the following command inside the `<python3_root>/Scripts` directory
```sh
pip install path/to/your/downloaded/file.whl
```

The next step is to run CMake to generate the compilation database. The compilation
database contains compiler flags that clang-tidy uses to check the source files.

Make sure Python 3, CMake, MinGW-w64, and FileCheck are on the path.
Note that two `bin` directories of MinGW-w64 should be on the path: `<mingw-w64-root>/bin`,
and `<mingw-w64-root>/x86_64-w64-mingw32/bin`. FileCheck's path is `<llvm-source-root>/build/bin`,
if you built it with the instructions in the previous section.

Then add the following CMake options to generate the compilation database
(substitute values inside `<>` with the actual paths) and build the CDDA source
and the custom clang-tidy executable with `mingw32-make`. In this tutorial we
run CMake and `mingw32-make` in the `build` subdirectory. Note that `DCATA_CLANG_TIDY_EXECUTABLE`
is defined instead of `DCATA_CLANG_TIDY_PLUGIN`.

```sh
-DCMAKE_EXPORT_COMPILE_COMMANDS=ON
-DLLVM_DIR="<llvm-source-root>/build/lib/cmake/llvm"
-DClang_DIR="<llvm-source-root>/build/lib/cmake/clang"
-DLLVM_INCLUDE_DIRS="<llvm-source-root>/llvm/include"
-DCLANG_INCLUDE_DIRS="<llvm-source-root>/clang/include"
-DCATA_CLANG_TIDY_EXECUTABLE=ON
-DCATA_CLANG_TIDY_INCLUDE_DIR="<llvm-source-root>/clang-tools-extra/clang-tidy"
-DCATA_CHECK_CLANG_TIDY="<llvm-source-root>/clang-tools-extra/test/clang-tidy/check_clang_tidy.py -clang-tidy=<cdda-source-root>/build/tools/clang-tidy-plugin/CataAnalyzer.exe"
```

Next, change the directory back to the source root and run `tools/fix-compilation-database.py`
with Python 3 to fix some errors in the compilation database. Then the compilation
database should be usable by clang-tidy.

If you want to check if the custom checks are working correctly, run the following
script.

```sh
python3 <llvm-source-root>/llvm/utils/lit/lit.py -v build/tools/clang-tidy-plugin/test
```

Finally, use the following command to run clang-tidy with the custom checks.
In the following command, the first line of "-extra-arg"s are used to tell
clang-tidy to mimic g++ behavior, and the second line of "-extra-arg"s are
used to tell clang-tidy to use clang's x86intrin.h instead of g++'s, so as
to avoid compiler errors.

```sh
python3 <llvm-source-root>/clang-tools-extra/clang-tidy/tool/run-clang-tidy.py \
    -clang-tidy-binary=build/tools/clang-tidy-plugin/CataAnalyzer.exe \
    -p=build "\.cpp$" \
    -extra-arg=-target -extra-arg=x86_64-pc-windows-gnu -extra-arg=-pthread -extra-arg=-DSDL_DISABLE_ANALYZE_MACROS \
    -extra-arg=-isystem -extra-arg=<llvm-source-root>/clang/lib/Headers
```

You can also add `-fix-errors` to apply fixes reported by the checks or
`-checks="-*,xxx,yyy"` to specify the checks you would like to run.

## include-what-you-use

[include-what-you-use](https://github.com/include-what-you-use/include-what-you-use)
(IWYU) is a project intended to optimize includes.  It will calculate the
required headers and add and remove includes as appropriate.

Running IWYU on this codebase revealed some issues.  You will need a version of IWYU
where the following PR has been merged (which has not yet happened at time of
writing, but with luck might make it into the clang-10 release of IWYU):

* https://github.com/include-what-you-use/include-what-you-use/pull/775

Once you have IWYU built, build the codebase using CMake, with
`CMAKE_EXPORT_COMPILE_COMMANDS=ON` on to create a compilation database
(Look for `compile_commands.json` in the build dir to see whether that worked).

Then run:

```
iwyu_tool.py -p $CMAKE_BUILD_DIR/compile_commands.json -- -Xiwyu --mapping_file=$PWD/tools/iwyu/cata.imp | fix_includes.py --nosafe_headers --reorder
```

IWYU will sometimes add C-style library headers which clang-tidy doesn't like,
so you might need to run clang-tidy (as described above) and then re-run IWYU a
second time.

There are mapping files in `tools/iwyu` intended to help IWYU pick the right
headers.  Mostly they should be fairly obvious, but the SDL mappings might
warrant further explanation.  `sdl.imp` maps the individual SDL headers onto
the `<SDL3/SDL.h>` umbrella, so IWYU asks for one include rather than a dozen
internal ones.  Project code reaches that umbrella through `sdl_wrappers.h`,
which exports it along with SDL_image and SDL_ttf.  Two headers are public in
the mapping instead: `SDL_version.h` and `SDL_stdinc.h`, so that a caller
needing only version numbers or the allocator hooks can include them directly
without pulling in the whole of SDL.  `sdl_version_wrappers.h` and
`cata_allocator.cpp` do exactly that.

We have to use IWYU pragmas in some situations.  Some of the reasons are:

* IWYU has a concept of [associated
  headers](https://github.com/include-what-you-use/include-what-you-use/blob/master/docs/IWYUPragmas.md#iwyu-pragma-associated),
  where each cpp file can have some number of such headers.  The cpp file is
  expected to define the things declared in those headers.  In Cata, the
  mapping between headers and cpp files is not nearly so simple, so there are
  files with multiple associated headers, and files with none.  Headers that
  are not the associated header of any cpp file will not get their includes
  updated, which could lead to broken builds, so ideally all headers would be
  associated to some cpp file.  You can use the following command to get a list
  of headers which are not currently associated to any cpp file (requires GNU
  sed):

```
diff <(ls src/*.h | sed 's!.*/!!') <(for i in src/*.cpp; do echo $i; sed -n '/^#include/{p; :loop n; p; /^$/q; b loop}' $i; done | grep 'e "' | grep -o '"[^"]*"' | sort -u | tr -d '"')
```

* Due to a [clang bug](https://bugs.llvm.org/show_bug.cgi?id=20666), uses in
  template arguments to explicit instantiations are not counted, which leads to
  some need for `IWYU pragma: keep`.

* Due to
  [these](https://github.com/include-what-you-use/include-what-you-use/blob/4909f206b46809775e9b5381f852eda62cbf4bf7/iwyu.cc#L1617)
  [missing](https://github.com/include-what-you-use/include-what-you-use/blob/4909f206b46809775e9b5381f852eda62cbf4bf7/iwyu.cc#L1629)
  features of IWYU, it does not count uses in template arguments to return
  types, which leads to other requirements for `IWYU pragma: keep`.

* IWYU seems to have particular trouble with types used in maps and
  `cata::optional` (NOTE: cata::optional replaced with std::optional around the C++17 migration).
  Have not looked into this in detail, but again worked around it with pragmas.

## Python and pyvips on Windows

They are needed to work with `compose.py` and some other tileset infrastructure scripts. See [TILESET.md](/doc/TILESET.md#pyvips)
