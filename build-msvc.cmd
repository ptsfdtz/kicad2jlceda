@echo off
setlocal
set "VSLANG=1033"
set "VSBT=C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools"
if defined KICAD2EDA_VSBT set "VSBT=%KICAD2EDA_VSBT%"
call "%VSBT%\VC\Auxiliary\Build\vcvars64.bat" || exit /b 1
set "CMAKE_ROOT=%VSBT%\Common7\IDE\CommonExtensions\Microsoft\CMake"
set "PATH=%CMAKE_ROOT%\CMake\bin;%CMAKE_ROOT%\Ninja;%PATH%"
cmake -S "%~dp0." -B "%~dp0build" -G Ninja -DCMAKE_BUILD_TYPE=Release || exit /b 1
cmake --build "%~dp0build" || exit /b 1
ctest --test-dir "%~dp0build" --output-on-failure || exit /b 1
