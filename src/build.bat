@echo off
setlocal
set "CXX=E:\DevTools\msys64\clang64\bin\clang++.exe"
if not exist "%CXX%" (
    echo [ERROR] clang++ not found at %CXX%
    exit /b 1
)
cd /d "%~dp0"
echo Building ImmortalBody.dll ...
"%CXX%" -O2 -shared -fno-exceptions -fno-rtti -Wall -Wextra ImmortalBody.cpp exports.def -o ..\ImmortalBody.dll -lkernel32 -Wl,--gc-sections -s
if errorlevel 1 (
    echo [ERROR] Build failed!
    exit /b 1
)
echo [OK] Built ..\ImmortalBody.dll
exit /b 0
