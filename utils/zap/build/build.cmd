@echo off
rem Builds Zap with its build tool (build.cpp here, the reference app's tools\build.cpp) and the rules in rules\: build.cmd
rem --out BUILD_DIR [--jobs N] [--option MODE]... [-KeepIntermediates is implied] [--verbose] [--times] [--dump FILE]
rem [TARGET...], MODE one of rules\build.txt's: lto_thin, lto_full, profile, instrument, multicall, trace, debuginfo.
rem The toolchain lands in BUILD_DIR\toolchain, the build tree in BUILD_DIR\tree. The tool of BUILD_DIR, else one
rem compiled here with the bootstrap toolchain of toolchain.json (%LOCALAPPDATA%\Zap-toolchain\TAG), finds Visual
rem Studio and the Windows SDK, takes the build directory's lock and hands the run to the tool compiled from this
rem checkout.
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
if exist "%tool%" goto run
for /f "tokens=2 delims=:, " %%v in ('findstr /c:"\"tag\"" "%~dp0toolchain.json"') do set "tag=%%~v"
set "bin=%LOCALAPPDATA%\Zap-toolchain\%tag%\bin"
if not exist "%bin%\clang.exe" (
    echo build: no bootstrap toolchain in %bin%
    exit /b 1
)
md "%out%\tree" 2>nul
"%bin%\clang.exe" -Oz -std=c++23 -nostdinc -ffreestanding -fno-exceptions -fno-rtti -fno-stack-protector ^
    -mno-stack-arg-probe -fno-vectorize -fno-slp-vectorize -fno-unroll-loops -Wall -Wextra -I "%~dp0include" ^
    -fuse-ld=lld -nostdlib -Wl,/entry:start,/subsystem:console,ntdll.lib,kernel32.lib -o "%tool%" "%~dp0build.cpp" ^
    || exit /b 1
:run
"%tool%" --checkout "%checkout%" --tool "%~dp0build.cpp" --pin "%~dp0toolchain.json" --rules "%~dp0rules" ^
    -KeepIntermediates %*
exit /b %errorlevel%
