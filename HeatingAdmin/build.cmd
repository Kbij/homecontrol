@echo off
rem Builds HeatingAdmin without opening Visual Studio.
rem Usage: build.cmd        build only
rem        build.cmd run    build and start the program
setlocal
cd /d "%~dp0"

set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
set "MSBUILD="
if exist "%VSWHERE%" (
    for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.Component.MSBuild -find MSBuild\**\Bin\MSBuild.exe`) do (
        if not defined MSBUILD set "MSBUILD=%%i"
    )
)
if not defined MSBUILD (
    echo MSBuild not found. Install Visual Studio or the Visual Studio Build Tools.
    goto failed
)

"%MSBUILD%" HeatingAdmin.csproj /t:Rebuild /p:Configuration=Release /p:Platform=AnyCPU /nologo /v:minimal
if errorlevel 1 goto failed

echo.
echo Build succeeded: %~dp0bin\Release\HeatingAdmin.exe
if /i "%~1"=="run" start "" "%~dp0bin\Release\HeatingAdmin.exe"
call :pauseWhenDoubleClicked
exit /b 0

:failed
echo.
echo BUILD FAILED
call :pauseWhenDoubleClicked
exit /b 1

rem Explorer starts the script with its full path: keep the window open to read the result
:pauseWhenDoubleClicked
echo %cmdcmdline% | "%SystemRoot%\System32\find.exe" /i "%~f0" >nul
if not errorlevel 1 pause
exit /b 0
