@echo off
setlocal
set PATH=C:\Dev-Cpp\TDM-GCC-64\bin;%PATH%

echo === Compiling valgrind_all_demo (STATIC) ===
gcc -ansi -pedantic -Wall -Wextra -Werror -O2 -DEXPORT= -I..\src valgrind_all_demo.c ..\lib\libfreeimg_static.a -lm -o valgrind_all_demo_static.exe
if %ERRORLEVEL% neq 0 exit /b %ERRORLEVEL%

echo === Running valgrind_all_demo_static.exe ===
valgrind_all_demo_static.exe
if %ERRORLEVEL% neq 0 exit /b %ERRORLEVEL%

echo.
echo === Compiling valgrind_all_demo (DLL) ===
gcc -ansi -pedantic -Wall -Wextra -Werror -O2 -DEXPORT= -I..\src valgrind_all_demo.c ..\lib\freeimg.dll.a -lm -o valgrind_all_demo_dll.exe
if %ERRORLEVEL% neq 0 exit /b %ERRORLEVEL%

copy /Y ..\lib\freeimg.dll . >nul
echo === Running valgrind_all_demo_dll.exe ===
valgrind_all_demo_dll.exe
set EC=%ERRORLEVEL%
del /Q valgrind_all_demo_static.exe valgrind_all_demo_dll.exe freeimg.dll 2>nul
exit /b %EC%
