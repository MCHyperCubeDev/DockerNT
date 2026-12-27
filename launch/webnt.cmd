@echo off
rem Starts the desktop. "webnt help" has the rest.
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0webnt.ps1" %*
if errorlevel 1 pause
