@echo off
REM ============================================================
REM  ST-Link Flash Script
REM  Usage: double-click to run, or execute from command line
REM ============================================================

setlocal
cd /d "%~dp0"
set "PROG=%STM32_PROGRAMMER_CLI%"
if not defined PROG for %%I in (STM32_Programmer_CLI.exe) do set "PROG=%%~$PATH:I"
if not defined PROG set "PROG=%LOCALAPPDATA%\stm32cube\bundles\programmer\2.23.0\bin\STM32_Programmer_CLI.exe"
if not exist "%PROG%" (
    echo [ERROR] Set STM32_PROGRAMMER_CLI to the full path of STM32_Programmer_CLI.exe.
    pause
    exit /b 1
)

REM Auto-detect ELF: prefer Release, fallback to Debug
set ELF=build\Release\light.elf
if not exist %ELF% set ELF=build\Debug\light.elf

echo.
echo === ST-Link Flash ===
echo ELF: %ELF%
echo.

REM Check ELF file
if not exist %ELF% (
    echo [ERROR] %ELF% not found
    echo Please build the project first
    pause
    exit /b 1
)

REM Check ST-Link connection
echo [1/3] Checking ST-Link connection...
"%PROG%" -c port=swd
if %errorlevel% neq 0 (
    echo [ERROR] Cannot connect to ST-Link. Check:
    echo   - ST-Link connected via USB
    echo   - SWDIO to PA13, SWCLK to PA14
    echo   - Common GND between ST-Link and STM32
    pause
    exit /b 1
)

REM Flash
echo.
echo [2/3] Flashing...
"%PROG%" -c port=swd -w %ELF% -v
if %errorlevel% neq 0 (
    echo [ERROR] Flash failed
    pause
    exit /b 1
)

REM Reset and run
echo.
echo [3/3] Reset and run...
"%PROG%" -c port=swd -Rst
if errorlevel 1 exit /b 1

echo.
echo === Flash OK! ===
echo USB CDC: connect the board Micro-USB data port.
pause
