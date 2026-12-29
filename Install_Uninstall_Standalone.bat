@echo off
chcp 65001 >nul
setlocal EnableExtensions EnableDelayedExpansion

title ImmortalBody - Standalone Installer / Uninstaller

set "MOD_DIR=%~dp0"
if "%MOD_DIR:~-1%"=="\" set "MOD_DIR=%MOD_DIR:~0,-1%"

set "DLL_NAME=ImmortalBody.dll"
set "INI_NAME=ImmortalBody.ini"
set "MOD_NAME=ImmortalBody.mod"
set "PLUGIN_LINE=Plugin=ImmortalBody"

:: Auto-detect Kenshi root folder
set "KENSHI_ROOT="

:: Case 1: Inside <Kenshi>\mods\ImmortalBody\
if exist "%MOD_DIR%\..\..\kenshi_x64.exe" (
    for %%I in ("%MOD_DIR%\..\..") do set "KENSHI_ROOT=%%~fI"
)

:: Case 2: Inside Steam Workshop <SteamApps>\workshop\content\233860\<id>\
if not defined KENSHI_ROOT (
    if exist "%MOD_DIR%\..\..\..\..\common\Kenshi\kenshi_x64.exe" (
        for %%I in ("%MOD_DIR%\..\..\..\..\common\Kenshi") do set "KENSHI_ROOT=%%~fI"
    )
)

:: Case 3: Current directory already is Kenshi root
if not defined KENSHI_ROOT (
    if exist "%MOD_DIR%\kenshi_x64.exe" set "KENSHI_ROOT=%MOD_DIR%"
)

:: Fallback: Ask user
if not defined KENSHI_ROOT (
    echo [!] Could not auto-detect Kenshi folder.
    echo [!] 未能自动识别 Kenshi 根目录。
    set /p "KENSHI_ROOT=Please paste Kenshi folder path (containing kenshi_x64.exe): "
    set "KENSHI_ROOT=!KENSHI_ROOT:"=!"
)

if not exist "%KENSHI_ROOT%\kenshi_x64.exe" (
    echo [ERROR] kenshi_x64.exe not found in: "%KENSHI_ROOT%"
    echo [错误] 该目录下未找到 kenshi_x64.exe。
    pause
    exit /b 1
)

set "CFG_FILE=%KENSHI_ROOT%\Plugins_x64.cfg"
set "CFG_BAK=%KENSHI_ROOT%\Plugins_x64.cfg.bak"

echo ============================================================
echo   ImmortalBody (不灭之躯) - Standalone Ogre Plugin Manager
echo   零前置独立安装/卸载工具（不修改 kenshi_x64.exe 本体）
echo ============================================================
echo Kenshi root : %KENSHI_ROOT%
echo Mod folder  : %MOD_DIR%
echo.
echo   [1] Install / Update (安装或更新 DLL，保留已有 INI 设置)
echo   [2] Uninstall        (卸载并还原 Plugins_x64.cfg)
echo   [3] Check Status     (查看当前安装状态)
echo   [0] Exit             (退出)
echo.
set "CHOICE="
set /p "CHOICE=Select [0-3]: "

if "%CHOICE%"=="1" goto :DO_INSTALL
if "%CHOICE%"=="2" goto :DO_UNINSTALL
if "%CHOICE%"=="3" goto :DO_STATUS
exit /b 0

:DO_INSTALL
if not exist "%MOD_DIR%\%DLL_NAME%" (
    echo [ERROR] Missing "%MOD_DIR%\%DLL_NAME%"
    pause
    exit /b 1
)
if not exist "%CFG_FILE%" (
    echo [ERROR] Missing "%CFG_FILE%"
    pause
    exit /b 1
)

:: Backup Plugins_x64.cfg once
if not exist "%CFG_BAK%" (
    copy /y "%CFG_FILE%" "%CFG_BAK%" >nul
    echo [OK] Backed up Plugins_x64.cfg -> Plugins_x64.cfg.bak
)

:: Copy DLL
copy /y "%MOD_DIR%\%DLL_NAME%" "%KENSHI_ROOT%\%DLL_NAME%" >nul
if errorlevel 1 (
    echo [ERROR] Failed to copy %DLL_NAME%. Please close Kenshi and retry.
    pause
    exit /b 1
)
echo [OK] Copied %DLL_NAME% to "%KENSHI_ROOT%\"

:: Copy default INI only if user doesn't already have one
if exist "%KENSHI_ROOT%\%INI_NAME%" (
    echo [INFO] Existing %INI_NAME% preserved.
) else (
    if exist "%MOD_DIR%\%INI_NAME%" (
        copy /y "%MOD_DIR%\%INI_NAME%" "%KENSHI_ROOT%\%INI_NAME%" >nul
        echo [OK] Copied default %INI_NAME% to "%KENSHI_ROOT%\"
    )
)

:: Append Plugin=ImmortalBody idempotently
findstr /i /x /c:"%PLUGIN_LINE%" "%CFG_FILE%" >nul
if errorlevel 1 (
    >> "%CFG_FILE%" echo.
    >> "%CFG_FILE%" echo %PLUGIN_LINE%
    echo [OK] Added "%PLUGIN_LINE%" to Plugins_x64.cfg
) else (
    echo [INFO] "%PLUGIN_LINE%" already present in Plugins_x64.cfg
)

echo.
echo [DONE] ImmortalBody plugin installed! (No RE_Kenshi required.)
echo        Remember to also check "%MOD_NAME%" in the Kenshi launcher!
echo [完成] 插件安装成功！（零前置，无需 RE_Kenshi）
echo        请别忘了在 Kenshi 启动器 Mod 列表中勾选 "%MOD_NAME%"！
echo        Log file after launch: %KENSHI_ROOT%\ImmortalBody.log
pause
exit /b 0

:DO_UNINSTALL
if exist "%KENSHI_ROOT%\%DLL_NAME%" (
    del /f /q "%KENSHI_ROOT%\%DLL_NAME%"
    echo [OK] Removed %KENSHI_ROOT%\%DLL_NAME%
) else (
    echo [INFO] %DLL_NAME% not found in Kenshi root.
)

if exist "%CFG_FILE%" (
    findstr /i /v /x /c:"%PLUGIN_LINE%" "%CFG_FILE%" > "%CFG_FILE%.tmp"
    move /y "%CFG_FILE%.tmp" "%CFG_FILE%" >nul
    echo [OK] Removed "%PLUGIN_LINE%" from Plugins_x64.cfg
)

echo.
echo [DONE] ImmortalBody plugin uninstalled. Your %INI_NAME% (if any) was kept.
echo [完成] 插件已卸载（如有自定义 %INI_NAME% 已保留，可自行删除）。
pause
exit /b 0

:DO_STATUS
echo --- Status / 状态 ---
if exist "%KENSHI_ROOT%\%DLL_NAME%" (
    echo DLL in root     : INSTALLED (%KENSHI_ROOT%\%DLL_NAME%)
) else (
    echo DLL in root     : NOT INSTALLED
)
if exist "%KENSHI_ROOT%\%INI_NAME%" (
    echo INI in root     : PRESENT (%KENSHI_ROOT%\%INI_NAME%)
) else (
    echo INI in root     : NOT PRESENT (using defaults or mod folder INI)
)
findstr /i /x /c:"%PLUGIN_LINE%" "%CFG_FILE%" >nul 2>&1
if errorlevel 1 (
    echo Plugins_x64.cfg : NOT REGISTERED
) else (
    echo Plugins_x64.cfg : REGISTERED (%PLUGIN_LINE%)
)
if exist "%KENSHI_ROOT%\mods\ImmortalBody\%MOD_NAME%" (
    echo Race mod        : PRESENT (%KENSHI_ROOT%\mods\ImmortalBody\%MOD_NAME%)
) else (
    echo Race mod        : NOT FOUND in mods\ImmortalBody\
)
if exist "%KENSHI_ROOT%\ImmortalBody.log" (
    echo Last log        : %KENSHI_ROOT%\ImmortalBody.log
) else (
    echo Last log        : (none yet - launch game once)
)
echo.
pause
exit /b 0
