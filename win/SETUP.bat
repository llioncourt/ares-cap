@echo off
setlocal
cd /d "%~dp0"
title ares-cap - setup
echo ============================================
echo   ARES-CAP - SETUP (tudo fica em .\tools)
echo ============================================
set "T=%~dp0tools"
if not exist "%T%" mkdir "%T%"

REM ---------- Python portatil (embeddable, so biblioteca padrao: basta para mux.py) ----------
if exist "%T%\python\python.exe" goto :pyok
echo [1/2] Baixando Python portatil (~11 MB)...
powershell -NoProfile -ExecutionPolicy Bypass -Command "$ProgressPreference='SilentlyContinue'; $ErrorActionPreference='Stop'; Invoke-WebRequest 'https://www.python.org/ftp/python/3.12.7/python-3.12.7-embed-amd64.zip' -OutFile '%T%\py.zip'; Expand-Archive '%T%\py.zip' '%T%\python' -Force; Remove-Item '%T%\py.zip'" || goto :erro
:pyok
echo [1/2] Python OK

REM ---------- ffmpeg portatil ----------
if exist "%T%\ffmpeg\bin\ffmpeg.exe" goto :ffok
echo [2/2] Baixando ffmpeg portatil (~110 MB)...
powershell -NoProfile -ExecutionPolicy Bypass -Command "$ProgressPreference='SilentlyContinue'; $ErrorActionPreference='Stop'; Invoke-WebRequest 'https://www.gyan.dev/ffmpeg/builds/ffmpeg-release-essentials.zip' -OutFile '%T%\ff.zip'; Expand-Archive '%T%\ff.zip' '%T%\ff_tmp' -Force; $d = Get-ChildItem '%T%\ff_tmp' | Select-Object -First 1; Move-Item $d.FullName '%T%\ffmpeg'; Remove-Item '%T%\ff_tmp','%T%\ff.zip' -Recurse -Force" || goto :erro
:ffok
echo [2/2] ffmpeg OK
echo.
echo PRONTO. Use CAPTURE.bat.
pause
exit /b 0
:erro
echo *** Deu erro. Copie a mensagem acima e me mande. ***
pause
exit /b 1
