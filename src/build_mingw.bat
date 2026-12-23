@echo off
setlocal
REM Build HookMine plugin DLL on A: (no C: toolchain required beyond msys64 on A:)
set "GPP=A:\msys64\ucrt64\bin\g++.exe"
if not exist "%GPP%" (
  echo g++ not found at %GPP%
  exit /b 1
)

set "ROOT=%~dp0"
set "SRC=%ROOT%src\HookMine.cpp"
set "OUT=%ROOT%dist\HookMine\HookMine.dll"

if not exist "%ROOT%dist\HookMine" mkdir "%ROOT%dist\HookMine"

"%GPP%" -shared -O2 -std=c++17 -static -static-libgcc -static-libstdc++ ^
  -I"%ROOT%include" ^
  -o "%OUT%" "%SRC%" ^
  -Wl,--out-implib,"%ROOT%dist\HookMine\libHookMine.a"

if errorlevel 1 (
  echo Build failed.
  exit /b 1
)

copy /Y "%ROOT%mod.json" "%ROOT%dist\HookMine\mod.json" >nul
echo Built: %OUT%
echo.
echo Deploy (manual): copy the folder dist\HookMine\ to
echo   B:\SteamLibrary\steamapps\common\Dishonored2\Mods\HookMine\
echo Then launch the game and check Dishonored2\D2ModLoader.log for "mio.hookmine".
endlocal
