@echo off
setlocal enabledelayedexpansion

echo ========================================================
echo   Installing FoxVC v0.7.1-Titan for Windows (Zero Python)
echo ========================================================

set "FOX_DIR=%~dp0"
if not exist "%FOX_DIR%bin" mkdir "%FOX_DIR%bin"

set "BUILT=0"

:: 1. Prefer GCC (MinGW / MSYS2 / w64devkit)
where gcc >nul 2>nul
if %ERRORLEVEL% EQU 0 (
    echo [1/2] Compiling native foxvc.exe with GCC...
    gcc -O3 -Wall -Wextra -Werror -I"%FOX_DIR%engine" ^
        "%FOX_DIR%engine\fox_lexer.c" ^
        "%FOX_DIR%engine\fox_parser.c" ^
        "%FOX_DIR%engine\fox_codegen.c" ^
        "%FOX_DIR%engine\foxvm.c" ^
        "%FOX_DIR%engine\foxvc_cli.c" ^
        -o "%FOX_DIR%bin\foxvc.exe" -lm
    if !ERRORLEVEL! EQU 0 set "BUILT=1"
)

:: 2. Fallback to Clang
if "%BUILT%"=="0" (
    where clang >nul 2>nul
    if %ERRORLEVEL% EQU 0 (
        echo [1/2] Compiling native foxvc.exe with Clang...
        clang -O3 -Wall -Wextra -Werror -I"%FOX_DIR%engine" ^
            "%FOX_DIR%engine\fox_lexer.c" ^
            "%FOX_DIR%engine\fox_parser.c" ^
            "%FOX_DIR%engine\fox_codegen.c" ^
            "%FOX_DIR%engine\foxvm.c" ^
            "%FOX_DIR%engine\foxvc_cli.c" ^
            -o "%FOX_DIR%bin\foxvc.exe" -lm
        if !ERRORLEVEL! EQU 0 set "BUILT=1"
    )
)

:: 3. Fallback to MSVC cl.exe
if "%BUILT%"=="0" (
    where cl >nul 2>nul
    if %ERRORLEVEL% EQU 0 (
        echo [1/2] Compiling native foxvc.exe with MSVC cl...
        cl /nologo /O2 /W3 /I"%FOX_DIR%engine" ^
            "%FOX_DIR%engine\fox_lexer.c" ^
            "%FOX_DIR%engine\fox_parser.c" ^
            "%FOX_DIR%engine\fox_codegen.c" ^
            "%FOX_DIR%engine\foxvm.c" ^
            "%FOX_DIR%engine\foxvc_cli.c" ^
            /Fe:"%FOX_DIR%bin\foxvc.exe"
        if !ERRORLEVEL! EQU 0 set "BUILT=1"
    )
)

if "%BUILT%"=="0" (
    echo.
    echo [ERROR] No C compiler ^(gcc, clang, or cl^) found in PATH.
    echo Install w64devkit/MinGW-w64 or LLVM/Clang or Build Tools for Visual Studio,
    echo or download prebuilt foxvc.exe from GitHub Releases. Python is NOT required.
    pause
    exit /b 1
)

:: Install foxvc.cmd shim into default WindowsApps PATH
set "TARGET_DIR=%LOCALAPPDATA%\Microsoft\WindowsApps"
if not exist "%TARGET_DIR%" mkdir "%TARGET_DIR%"

echo [2/2] Registering foxvc command shim in %TARGET_DIR%...
> "%TARGET_DIR%\foxvc.cmd" echo @echo off
>> "%TARGET_DIR%\foxvc.cmd" echo "%FOX_DIR%bin\foxvc.exe" %%*

echo.
echo ========================================================
echo   [SUCCESS] FoxVC installed natively (Zero Python!)
echo   Open Command Prompt / PowerShell and type: foxvc --version
echo ========================================================
pause
