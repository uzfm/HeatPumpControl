@echo off
call "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat" >nul
if errorlevel 1 exit /b 1
if not exist build\tests mkdir build\tests
cl /nologo /std:c11 /W3 /D_CRT_SECURE_NO_WARNINGS /I src scripts\test_history_csv.c src\history_csv.c /Fe:build\tests\test_history_csv.exe /Fo:build\tests\ /link >build\tests\history-compile.log 2>&1
if errorlevel 1 type build\tests\history-compile.log
if errorlevel 1 exit /b 1
build\tests\test_history_csv.exe
if errorlevel 1 exit /b 1
cl /nologo /std:c11 /W3 /D_CRT_SECURE_NO_WARNINGS /I src scripts\test_measurement_decode.c src\measurement_decode.c /Fe:build\tests\test_measurement_decode.exe /Fo:build\tests\ /link >build\tests\measurement-compile.log 2>&1
if errorlevel 1 type build\tests\measurement-compile.log
if errorlevel 1 exit /b 1
build\tests\test_measurement_decode.exe
