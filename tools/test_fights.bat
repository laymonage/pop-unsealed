@echo off
python "%~dp0test_fights.py" %*
if errorlevel 1 pause
