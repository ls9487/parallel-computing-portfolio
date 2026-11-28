@echo off
setlocal EnableExtensions DisableDelayedExpansion
cd /d "%~dp0"
python "%~dp0resume_ab_timing_4k.py"
exit /b %errorlevel%
