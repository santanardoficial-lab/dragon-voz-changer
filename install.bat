@echo off
net session >nul 2>nul || (echo Ejecuta como administrador & pause & exit /b 1)
set "DEST=%CommonProgramFiles%\VST3\DragonVozChanger.vst3"
if /i "%1"=="quitar" (rmdir /s /q "%DEST%" & echo Desinstalado & pause & exit /b 0)
set "SRC=%~dp0build\DVC_artefacts\Release\VST3\DragonVozChanger.vst3"
if not exist "%SRC%" (echo Primero ejecuta build.bat & pause & exit /b 1)
xcopy /e /i /y "%SRC%" "%DEST%" && echo Instalado en %DEST%
pause
