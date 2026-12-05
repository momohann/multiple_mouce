@echo off
rem MultiMouse cleanup: removes what MultiMouse left behind and restores the mouse settings.
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0MultiMouse-Cleanup.ps1" %*
