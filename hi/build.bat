@echo off
setlocal
cd /d "%~dp0"
where cl >nul 2>&1 || (echo [!] run this from an x64 Native Tools prompt & exit /b 1)
if not exist dist mkdir dist
cl /nologo /std:c++17 /O2 /MT /EHsc /W3 /permissive- /GS /guard:cf ^
   /DUNICODE /D_UNICODE /DNOMINMAX /Fo:dist\ /Fd:dist\ /Fe:dist\SystemSettings.exe CtBot.cpp ^
   /link /SUBSYSTEM:WINDOWS /DYNAMICBASE /NXCOMPAT /HIGHENTROPYVA /RELEASE || exit /b 1
del /q dist\*.obj dist\*.pdb 2>nul
echo built dist\SystemSettings.exe