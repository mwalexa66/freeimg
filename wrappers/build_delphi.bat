@echo off
setlocal
set "DCC64=C:\Program Files (x86)\Embarcadero\Studio\37.0\bin\dcc64.exe"
set "LIB64=C:\Program Files (x86)\Embarcadero\Studio\37.0\lib\Win64\release"
set "NS=Winapi;System.Win;Data.Win;Datasnap.Win;Web.Win;Soap.Win;Xml.Win;System;Xml;Data;Datasnap;Web;Soap"

if not exist out_delphi mkdir out_delphi
copy /Y ..\lib\freeimg.dll out_delphi\ >nul

"%DCC64%" -B -Q -NS"%NS%" -U"%LIB64%;." -E"out_delphi" -N0"out_delphi" delphi_demo.dpr
if %ERRORLEVEL% neq 0 exit /b %ERRORLEVEL%

pushd out_delphi
delphi_demo.exe
set EC=%ERRORLEVEL%
popd
rmdir /S /Q out_delphi 2>nul
exit /b %EC%
