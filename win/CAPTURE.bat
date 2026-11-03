@echo off
setlocal
cd /d "%~dp0"
REM ares-cap: captura sem janela de ROMs de Master System, Mega Drive e 32X com o core do ares.
REM uso:  CAPTURE.bat <rom> <quadros> <nome_saida> [script_de_input.txt] [escala]
REM ex.:  CAPTURE.bat "C:\roms\Golden Axe (World).md" 3600 goldenaxe_md
REM       CAPTURE.bat jogo.32x 7200 saida inputs.txt 3
if "%~3"=="" (
  echo uso: CAPTURE.bat ^<rom^> ^<quadros^> ^<nome_saida^> [script_de_input.txt] [escala]
  echo      script de input: uma linha por evento:  ^<quadro^> ^<porta 1^|2^> ^<botao^> ^<0^|1^>
  echo      botoes MD/32X: up down left right a b c x y z mode start   SMS: up down left right 1 2 pause
  pause
  exit /b 1
)
set "T=%~dp0tools"
if not exist "%T%\ffmpeg\bin\ffmpeg.exe" (echo Rode SETUP.bat primeiro. & pause & exit /b 1)
if not exist "%T%\python\python.exe" (echo Rode SETUP.bat primeiro. & pause & exit /b 1)
set "PATH=%T%\ffmpeg\bin;%PATH%"
set "INPUT="
if not "%~4"=="" set "INPUT=--input "%~4""
set "SCALE=%~5"
if "%SCALE%"=="" set "SCALE=1"
echo [1/2] Emulando e codificando o video...
"%~dp0ares-cap.exe" --rom "%~1" --frames %~2 --out "%~3" %INPUT% || goto :erro
echo [2/2] Juntando video e audio...
"%T%\python\python.exe" "%~dp0mux.py" "%~3" --scale %SCALE% || goto :erro
del "%~3_video.mp4" "%~3.pcm" 2>nul
echo.
echo PRONTO: %~3.mp4  (resolucao nativa x%SCALE%, 60 fps, audio do core)
pause
exit /b 0
:erro
echo *** Deu erro. Copie a mensagem acima e me mande. ***
pause
exit /b 1
