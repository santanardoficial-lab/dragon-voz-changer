@echo off
cd /d "%~dp0"
where cmake >nul 2>nul || (echo Falta CMake & pause & exit /b 1)
where git >nul 2>nul || (echo Falta Git & pause & exit /b 1)
cmake -B build -A x64 || (echo Error: revisa que Visual Studio tenga C++ & pause & exit /b 1)
cmake --build build --config Release --target DVC_VST3 || (echo Error de compilacion & pause & exit /b 1)
echo VST3 en build\DVC_artefacts\Release\VST3\DragonVozChanger.vst3
pause
