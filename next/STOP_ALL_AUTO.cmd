@echo off
setlocal EnableExtensions DisableDelayedExpansion
set "problem=0"
echo Requesting Auto live stop. Check PPro8 immediately.
echo This does not cancel orders or flatten positions.
if defined LOCALAPPDATA (
  set "folder=%LOCALAPPDATA%"
  call :signal
) else (
  echo WARNING: No user profile path.
  set "problem=1"
)
set "folder=%~dp0Live"
call :signal
for %%D in ("%~dp0..\..") do set "home=%%~fD"
set "folder=%home%\ImbalanceAutoOrderNext"
call :legacy
set "folder=%home%\Next_20261213_v2\ImbalanceAutoOrderNext_2.0.0_20261213_Windows-x64\Live"
call :legacy
set "folder=%~dp0..\ImbalanceAutoOrderNext_2.0.0_20261213_Windows-x64\Live"
if exist "%folder%\ImbalanceNextLive.exe" call :signal
echo Verify each running instance. Other installations may still be active.
echo Markers persist. Reconcile orders and positions before removing them.
if not "%problem%"=="0" echo WARNING: One or more stop markers failed. Stop manually now.
if /i not "%~1"=="quiet" pause
exit /b %problem%

:legacy
if exist "%folder%\ImbalanceNextLive.exe" goto signal
echo Not located: "%folder%"
exit /b 0

:signal
if not exist "%folder%\." goto failed
if not exist "%folder%\STOP_AUTO_LIVE" type nul >>"%folder%\STOP_AUTO_LIVE"
if not exist "%folder%\STOP_AUTO_LIVE" goto failed
echo Stop marker present: "%folder%\STOP_AUTO_LIVE"
exit /b 0

:failed
echo FAILED: "%folder%\STOP_AUTO_LIVE"
set "problem=1"
exit /b 1
