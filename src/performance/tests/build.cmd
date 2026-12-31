@echo off
setlocal
cd /d "%~dp0..\..\.."
if not exist build_vs\perf-tests mkdir build_vs\perf-tests
if not defined VCToolsInstallDir call "%ProgramFiles%\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat" >nul
if errorlevel 1 exit /b 1
cd build_vs\perf-tests
cl /nologo /utf-8 /EHsc /std:c++17 /DNOMINMAX /O2 /MP /I..\..\src ..\..\src\performance\tests\Driver.cpp ..\..\src\performance\*.cpp ..\..\src\bridge\FlightMapBriefXmlToJson.cpp ..\..\src\nav\FmsExporter.cpp bcrypt.lib /Fe:Driver.exe
