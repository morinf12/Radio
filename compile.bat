@echo off
REM Compile le firmware avec PlatformIO et enregistre la sortie dans build.log
cd /d "%~dp0"
set "PIO=pio"
where pio >nul 2>&1 || set "PIO=%USERPROFILE%\.platformio\penv\Scripts\pio.exe"
echo Compilation en cours, patience...
"%PIO%" run > build.log 2>&1
echo.
type build.log
echo.
echo Termine. La sortie est dans build.log.
pause
