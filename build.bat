@echo off
chcp 65001 >nul
title FlightMap 构建脚本
cd /d "%~dp0"

echo ================================
echo  FlightMap 构建脚本
echo  X-Plane 12 独立航图插件
echo ================================
echo.

REM SDK 路径（默认使用项目目录下的 SDK4.4.0r2/）
if not defined XPLM_SDK_DIR (
    set XPLM_SDK_DIR=%~dp0SDK4.4.0r2
)

REM 设置 X-Plane 数据路径（桌面测试用，可选；不设置时自动相对查找）
if not defined XPLANE_PATH (
    echo [提示] 未设置 XPLANE_PATH，桌面测试将按相对位置查找 Custom Data
)

echo [配置] XPLM_SDK_DIR=%XPLM_SDK_DIR%
echo [配置] XPLANE_PATH=%XPLANE_PATH%
echo.

REM 创建构建目录（使用独立目录，避免与已有的 MinGW build/ 缓存冲突）
set BUILD_DIR=build_vs
if not exist %BUILD_DIR% mkdir %BUILD_DIR%
cd %BUILD_DIR%

REM 如已有其他生成器的缓存，提示清理
if exist CMakeCache.txt (
    findstr /C:"CMAKE_GENERATOR:INTERNAL=Visual Studio 17 2022" CMakeCache.txt >nul
    if errorlevel 1 (
        echo [信息] 检测到旧生成器缓存，清理 %BUILD_DIR% 后重新配置...
        cd ..
        rmdir /s /q %BUILD_DIR%
        mkdir %BUILD_DIR%
        cd %BUILD_DIR%
    )
)

echo [1/3] 配置 CMake...
cmake .. -G "Visual Studio 17 2022" -A x64 ^
    -DXPLM_SDK_DIR="%XPLM_SDK_DIR%" ^
    -DBUILD_XPLM_PLUGIN=ON ^
    -DBUILD_DESKTOP_TEST=ON
if %errorlevel% neq 0 (
    echo [错误] CMake 配置失败
    pause
    exit /b 1
)
echo.

echo [2/3] 编译 + 自动打包...
cmake --build . --config Release
if %errorlevel% neq 0 (
    echo [错误] 编译失败
    pause
    exit /b 1
)
echo.

echo [3/3] 打包完成!
echo.
echo ================================
echo  构建+打包成功!
echo ================================
echo.
echo  输出目录: %~dp0FlightMap
echo    ├── win_x64/
echo    │   └── flightmap.xpl        (X-Plane 12 插件)
echo    └── res/webmap/
echo        ├── index.html           (航图页面)
echo        ├── js/navApi.js         (桥接层)
echo        └── assets/              (地图资源)
echo.
echo  直接部署:
echo    将 FlightMap 目录复制到 X-Plane 12/Resources/plugins/ 即可
echo.

cd ..
pause
