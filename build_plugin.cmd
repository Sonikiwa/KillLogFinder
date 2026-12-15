@echo off
setlocal
cd /d "%~dp0"
call "%~dp0tools\vcvars.cmd" x64
if errorlevel 1 exit /b 1
if not exist dist\KillLogFinder mkdir dist\KillLogFinder
cl /nologo /std:c++17 /EHsc /utf-8 /MT /O2 /W4 /LD /I tools\sdk-utf8 native\KillLogFinder.cpp /Fo:dist\KillLogFinder.obj /link /OUT:dist\KillLogFinder\KillLogFinder.aux2 /IMPLIB:dist\KillLogFinder.lib user32.lib gdi32.lib shell32.lib comdlg32.lib
exit /b %errorlevel%
