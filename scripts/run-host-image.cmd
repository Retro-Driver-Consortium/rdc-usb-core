@echo off
rem Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
python -I -B "%~dp0check_host_manifest.py" "%~1"
if not "%ERRORLEVEL%"=="0" exit /b 1
"%~1"
exit /b %ERRORLEVEL%
