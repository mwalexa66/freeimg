@echo off
setlocal
set PATH=C:\Dev-Cpp\TDM-GCC-64\bin;%PATH%
g++ -std=c++17 -Wall -Wextra -Werror -O2 -I..\src -I. cpp_demo.cpp ..\lib\libfreeimg_static.a -lm -o cpp_demo.exe
if %ERRORLEVEL% neq 0 exit /b %ERRORLEVEL%
cpp_demo.exe
set EC=%ERRORLEVEL%
del /Q cpp_demo.exe 2>nul
exit /b %EC%
