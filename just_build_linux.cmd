@echo off
setlocal
set "CLEAN=1"
set "INSTALL_DEPS=0"
set "WITH_SUMMARY=0"
set "ISOLATE_USERDIR=1"
set "RESET_USERDIR=0"
set "FAST_DEBUG=0"
for %%A in (%*) do (
  if /I "%%~A"=="--unclean" set "CLEAN=0"
  if /I "%%~A"=="--install-deps" set "INSTALL_DEPS=1"
  if /I "%%~A"=="--with-summary" set "WITH_SUMMARY=1"
  if /I "%%~A"=="--shared-userdir" set "ISOLATE_USERDIR=0"
  if /I "%%~A"=="--reset-userdir" set "RESET_USERDIR=1"
  if /I "%%~A"=="--fast" set "FAST_DEBUG=1"
  if /I "%%~A"=="-f" set "FAST_DEBUG=1"
  if /I "%%~A"=="--fast-debug" set "FAST_DEBUG=1"
)
if "%FAST_DEBUG%"=="1" set "CLEAN=0"
set "LLM_BG_SUMMARY_PYTHON=false"
if "%WITH_SUMMARY%"=="1" set "LLM_BG_SUMMARY_PYTHON=python3"
set "GIT_BRANCH=detached"
for /f "delims=" %%I in ('git rev-parse --abbrev-ref HEAD 2^>nul') do set "GIT_BRANCH=%%I"
if not defined GIT_BRANCH set "GIT_BRANCH=detached"
set "PROFILE_NAME=%GIT_BRANCH:/=_%"
set "PROFILE_NAME=%PROFILE_NAME:\=_%"
if "%PROFILE_NAME%"=="" set "PROFILE_NAME=default"
set "USERDIR_REL="
if "%ISOLATE_USERDIR%"=="1" set "USERDIR_REL=.userdata/%PROFILE_NAME%/"

for /f "delims=" %%I in ('wsl.exe wslpath -a "%cd%"') do set "WSL_REPO=%%I"
if "%WSL_REPO%"=="" (
  echo Failed to resolve WSL path for %cd%
  exit /b 1
)
if not "%USERDIR_REL%"=="" (
  echo Runtime userdir profile: %USERDIR_REL%
)
set "MAKE_RELEASE=1"
set "MAKE_SOUND=1"
set "MAKE_LOCALIZE=1"
set "MAKE_LANGUAGES=all"
set "MAKE_EXTRA="
if "%FAST_DEBUG%"=="1" (
  set "MAKE_RELEASE=0"
  set "MAKE_SOUND=0"
  set "MAKE_LOCALIZE=0"
  set "MAKE_LANGUAGES=none"
  set "MAKE_EXTRA= DEBUG_SYMBOLS=1 BACKTRACE=0"
  echo Using fast build profile ^(--fast / -f^): lower compile cost, auto-unclean.
)
set "WSL_BUILD_JOBS=6"
for /f "delims=" %%I in ('wsl.exe bash -lc "nproc"') do set "WSL_BUILD_JOBS=%%I"
if %WSL_BUILD_JOBS% GTR 6 set "WSL_BUILD_JOBS=6"
if %WSL_BUILD_JOBS% LSS 1 set "WSL_BUILD_JOBS=1"

echo Building in WSL at %WSL_REPO%
echo Using %WSL_BUILD_JOBS% Linux build jobs
wsl.exe bash -lc "if [ \"%INSTALL_DEPS%\" = \"1\" ]; then sudo apt-get update && sudo apt-get install -y pkg-config astyle libsdl3-dev libncursesw5-dev libsdl3-ttf-dev libsdl3-image-dev libsdl3-mixer-dev libfreetype6-dev glslang-tools libpulse-dev ccache gettext parallel && sudo apt-get autoremove -y; else echo Skipping Linux dependency bootstrap; fi && cd \"%WSL_REPO%\" && if [ \"%RESET_USERDIR%\" = \"1\" ] && [ -n \"%USERDIR_REL%\" ]; then echo Resetting userdir profile %USERDIR_REL%; rm -rf \"%USERDIR_REL%\"; fi && if [ -f \"config/options.linux.json\" ]; then echo Applying Linux LLM options snapshot; cp \"config/options.linux.json\" \"config/options.json\"; fi && if [ \"%CLEAN%\" = \"1\" ]; then echo Cleaning in WSL; rm -f pch/main-pch.hpp.gch pch/main-pch.hpp.d pch/tests-pch.hpp.gch pch/tests-pch.hpp.d obj/*/pch/main-pch.hpp.gch tests/pch/tests-pch.hpp.gch tests/pch/tests-pch.hpp.d tests/obj/pch/tests-pch.hpp.gch tests/obj/pch/tests-pch.hpp.d tests/obj/*/pch/tests-pch.hpp.gch tests/obj/*/pch/tests-pch.hpp.d tests/objwin/pch/tests-pch.hpp.gch tests/objwin/pch/tests-pch.hpp.d tests/objwin/*/pch/tests-pch.hpp.gch tests/objwin/*/pch/tests-pch.hpp.d zstd.a zstd_test.a cataclysm.a; if ! make clean; then echo make clean failed, continuing with artifact cleanup; fi; rm -f zstd.a zstd_test.a cataclysm.a pch/tests-pch.hpp.gch pch/tests-pch.hpp.d tests/pch/tests-pch.hpp.gch tests/pch/tests-pch.hpp.d tests/obj/pch/tests-pch.hpp.gch tests/obj/pch/tests-pch.hpp.d tests/obj/*/pch/tests-pch.hpp.gch tests/obj/*/pch/tests-pch.hpp.d tests/objwin/pch/tests-pch.hpp.gch tests/objwin/pch/tests-pch.hpp.d tests/objwin/*/pch/tests-pch.hpp.gch tests/objwin/*/pch/tests-pch.hpp.d; else echo Skipping clean in WSL; fi && export LLM_BG_SUMMARY_PYTHON=\"%LLM_BG_SUMMARY_PYTHON%\" && make -j%WSL_BUILD_JOBS% TILES=1 SOUND=%MAKE_SOUND% RELEASE=%MAKE_RELEASE% LOCALIZE=%MAKE_LOCALIZE% LANGUAGES=%MAKE_LANGUAGES% LINTJSON=0 ASTYLE=0%MAKE_EXTRA%"
