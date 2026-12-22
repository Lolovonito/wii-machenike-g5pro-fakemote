@echo off
chcp 65001 >nul
cd /d "%~dp0"
where py >nul 2>nul
if %errorlevel%==0 (
    py gyro_test.py %*
) else (
    python gyro_test.py %*
)
if errorlevel 1 pause
