@echo off
REM Build and start the dashboard with sample data.
mingw32-make
if errorlevel 1 exit /b 1
kv-snapshot.exe serve --demo --open %*
