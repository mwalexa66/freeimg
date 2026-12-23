@echo off
setlocal
if not exist out mkdir out
javac -encoding UTF-8 -d out com\freeimg\FreeImg.java com\freeimg\FreeImgDemo.java
if %ERRORLEVEL% neq 0 exit /b %ERRORLEVEL%
java -Dfile.encoding=UTF-8 -Dstdout.encoding=UTF-8 --enable-native-access=ALL-UNNAMED -cp out com.freeimg.FreeImgDemo
set EC=%ERRORLEVEL%
rmdir /S /Q out 2>nul
exit /b %EC%
