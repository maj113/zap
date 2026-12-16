@echo off
rem Builds Zap with its build tool (build.cpp here, a release's bin\zap-build) and the rules in rules\: build.cmd
rem --out BUILD_DIR [--jobs N] [--option MODE]... [-KeepIntermediates is implied] [--verbose] [--times] [--dump FILE]
rem [TARGET...], MODE one of rules\build.txt's: lto_full, profile, instrument, multicall, trace, debuginfo, stock.
rem The toolchain lands in BUILD_DIR\toolchain, the build tree in BUILD_DIR\tree. The bootstrap is ZAP_LLVM_BIN, else
rem the Zap release that toolchain.json pins, which this script fetches into %LOCALAPPDATA%\Zap-toolchain\TAG when it
rem is missing (curl and tar, the SHA-256 checked), also for a build directory that has a tool already (one built
rem before a change of the pin needs the new toolchain to rebuild itself). The tool of BUILD_DIR runs, else the
rem bootstrap's zap-build.exe (a stock LLVM has none: then its clang compiles build.cpp). The tool finds Visual Studio
rem and the Windows SDK, takes the build directory's lock and hands the run to the tool compiled from this checkout,
rem which it first rebuilds when this checkout's build.cpp changed.
setlocal
for %%i in ("%~dp0..\..\..") do set "checkout=%%~fi"
set "out="
set "next="
for %%a in (%*) do (
    if defined next (
        set "out=%%~fa"
        set "next="
    ) else if /i "%%~a"=="--out" set "next=1"
)
if not defined out (
    echo build: needs --out BUILD_DIR
    exit /b 2
)
set "tool=%out%\tree\launcher.exe"
set "bin=%ZAP_LLVM_BIN%"
if defined bin goto bootstrap
rem The pin: the first "repository", "tag", "asset" and "sha256" (the Windows asset's; the "linux" object follows).
rem Clear the names first: an environment variable such as a workflow's TAG would otherwise take the pin's place.
for %%f in (repository tag asset sha256) do set "%%f="
for %%f in (repository tag asset sha256) do (
    for /f "tokens=2 delims=:, " %%v in ('findstr /c:"\"%%f\"" "%~dp0toolchain.json"') do (
        if not defined %%f set "%%f=%%~v"
    )
)
set "cache=%LOCALAPPDATA%\Zap-toolchain"
set "bin=%cache%\%tag%\bin"
if exist "%bin%\zap-build.exe" goto bootstrap
echo build: fetching the bootstrap toolchain %tag%
set "staging=%cache%\%tag%.download"
rd /s /q "%staging%" 2>nul
md "%staging%\toolchain" || exit /b 1
"%SystemRoot%\System32\curl.exe" -fsSL --retry 5 -o "%staging%\%asset%" ^
    "https://github.com/%repository%/releases/download/%tag%/%asset%" || exit /b 1
certutil -hashfile "%staging%\%asset%" SHA256 | findstr /i /x "%sha256%" >nul || (
    echo build: %asset% of %tag% does not have the pinned SHA-256 %sha256%
    exit /b 1
)
"%SystemRoot%\System32\tar.exe" -xf "%staging%\%asset%" -C "%staging%\toolchain" || exit /b 1
rem The zip holds each image once: clang++.exe, ld.lld.exe and ld64.lld.exe are hard links to clang.exe and
rem lld-link.exe (a release that ships them as copies already has them).
set "unpacked=%staging%\toolchain\bin"
if not exist "%unpacked%\clang++.exe" mklink /H "%unpacked%\clang++.exe" "%unpacked%\clang.exe" >nul || exit /b 1
if not exist "%unpacked%\ld.lld.exe" mklink /H "%unpacked%\ld.lld.exe" "%unpacked%\lld-link.exe" >nul || exit /b 1
if not exist "%unpacked%\ld64.lld.exe" mklink /H "%unpacked%\ld64.lld.exe" "%unpacked%\lld-link.exe" >nul ^
    || exit /b 1
rd /s /q "%cache%\%tag%" 2>nul
move "%staging%\toolchain" "%cache%\%tag%" >nul || exit /b 1
rd /s /q "%staging%"
:bootstrap
if not exist "%bin%\clang.exe" (
    echo build: no bootstrap toolchain in %bin%
    exit /b 1
)
if exist "%tool%" goto run
if not exist "%bin%\zap-build.exe" goto stock
set "tool=%bin%\zap-build.exe"
goto run
:stock
rem A stock LLVM: its clang compiles the tool, its lld-link takes MSVC's options.
md "%out%\tree" 2>nul
"%bin%\clang.exe" -Oz -std=c++23 -nostdinc -ffreestanding -fno-exceptions -fno-rtti -fno-stack-protector ^
    -mno-stack-arg-probe -fno-vectorize -fno-slp-vectorize -fno-unroll-loops -Wall -Wextra -I "%~dp0include" ^
    -fuse-ld=lld -nostdlib -Wl,/entry:start,/subsystem:console,ntdll.lib,kernel32.lib -o "%tool%" "%~dp0build.cpp" ^
    || exit /b 1
:run
"%tool%" --checkout "%checkout%" --tool "%~dp0build.cpp" --pin "%~dp0toolchain.json" --rules "%~dp0rules" ^
    -KeepIntermediates %*
rem 100: the tool found no Visual Studio C++ toolset, Windows SDK or toolchain (the pin's, or ZAP_LLVM_BIN)
if errorlevel 100 if not errorlevel 101 echo build: no Visual Studio C++ toolset, Windows SDK or toolchain in %bin%
exit /b %errorlevel%
