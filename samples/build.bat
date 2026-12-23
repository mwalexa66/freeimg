@echo off
setlocal
set PATH=C:\Dev-Cpp\TDM-GCC-64\bin;%PATH%

echo === Compiling test_freeimg (STATIC) ===
gcc -ansi -pedantic -Wall -Wextra -Werror -O2 -DEXPORT= -I..\src test_freeimg.c ..\lib\libfreeimg_static.a -lm -o test_freeimg_static.exe
if errorlevel 1 exit /b 1

echo === Running test_freeimg_static.exe ===
test_freeimg_static.exe
if %ERRORLEVEL% neq 0 exit /b %ERRORLEVEL%

echo.
echo === Compiling test_freeimg (DLL) ===
gcc -ansi -pedantic -Wall -Wextra -Werror -O2 -DEXPORT= -I..\src test_freeimg.c ..\lib\freeimg.dll.a -lm -o test_freeimg_dll.exe
if %ERRORLEVEL% neq 0 exit /b %ERRORLEVEL%

copy /Y ..\lib\freeimg.dll . >nul
echo === Running test_freeimg_dll.exe ===
test_freeimg_dll.exe
set ERR=%ERRORLEVEL%
del /Q test_freeimg_static.exe test_freeimg_dll.exe freeimg.dll 2>nul
exit /b %ERR%
