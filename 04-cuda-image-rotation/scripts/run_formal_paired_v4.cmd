@echo off
setlocal EnableExtensions EnableDelayedExpansion
rem FIT3143 Applied #2 - Paired Benchmark Formal v4 Data Collection
rem Windows: x64 Native Tools Command Prompt for VS 2022
rem Design: 8 image resolutions x 4 CUDA block configurations x 2 reverse-order rounds.
rem Per config/round: 40 GPU warm-ups, 15 measured paired GPU executions,
rem and 15 CPU-before + 15 CPU-after timings. Never combines battery + AC data.

cd /d "%~dp0"
set "OUT=evidence\formal_paired_v4"
if exist "%OUT%" (
  echo ERROR: %OUT% already exists. No old evidence will be overwritten.
  exit /b 1
)
if not exist "image_rotation_paired_v3.cu" (
  echo ERROR: image_rotation_paired_v3.cu not found beside this script.
  exit /b 1
)
where nvcc >nul 2>&1
if errorlevel 1 (
  echo ERROR: nvcc unavailable. Run from VS 2022 x64 Developer Command Prompt.
  exit /b 1
)
where cl >nul 2>&1
if errorlevel 1 (
  echo ERROR: MSVC cl unavailable. Run from VS 2022 x64 Developer Command Prompt.
  exit /b 1
)
mkdir "%OUT%"
if errorlevel 1 exit /b 1
(
 echo Formal paired benchmark, v3 CUDA source, RTX 4050 AC-power intended.
 echo Angle 37 deg, bilinear inverse mapping, expanded canvas, synthetic RGB8 input.
 echo GPU warm-ups=40, repetitions=15, CPU warm-ups=3 before each CPU batch.
 echo Eight resolutions x four block configurations x two counterbalanced rounds = 64 configuration-runs.
 echo In-memory pipeline includes H2D, kernel and D2H. Excludes image disk I/O and allocations.
 echo Measurements from round 1 and round 2 must both be retained, no outlier deletion.
 echo Start date and time: %DATE% %TIME%
)>"%OUT%\protocol.txt"
echo Compiling v3 from source ...
nvcc -std=c++17 -O2 -arch=sm_89 image_rotation_paired_v3.cu -o image_rotation_paired_v3.exe > "%OUT%\compile_log.txt" 2>&1
if errorlevel 1 (
  type "%OUT%\compile_log.txt"
  echo ERROR: Compilation failed, experiment stopped.
  exit /b 1
)
certutil -hashfile image_rotation_paired_v3.cu SHA256 > "%OUT%\source_sha256.txt"
certutil -hashfile image_rotation_paired_v3.exe SHA256 > "%OUT%\executable_sha256.txt"
nvcc --version > "%OUT%\cuda_version.txt" 2>&1
cl > "%OUT%\msvc_version.txt" 2>&1
nvidia-smi > "%OUT%\nvidia_smi_before.txt" 2>&1

echo Round 1: increasing image size, ascending CUDA block configurations.
for %%W in (640 960 1280 1600 1920 2560 3200 3840) do (
  call :height %%W
  call :one 1 %%W !H! 8 8
  if errorlevel 1 exit /b 1
  call :one 1 %%W !H! 16 16
  if errorlevel 1 exit /b 1
  call :one 1 %%W !H! 32 8
  if errorlevel 1 exit /b 1
  call :one 1 %%W !H! 32 16
  if errorlevel 1 exit /b 1
)
nvidia-smi > "%OUT%\nvidia_smi_between.txt" 2>&1

echo Round 2: decreasing image size, reversed CUDA block configurations.
for %%W in (3840 3200 2560 1920 1600 1280 960 640) do (
  call :height %%W
  call :one 2 %%W !H! 32 16
  if errorlevel 1 exit /b 1
  call :one 2 %%W !H! 32 8
  if errorlevel 1 exit /b 1
  call :one 2 %%W !H! 16 16
  if errorlevel 1 exit /b 1
  call :one 2 %%W !H! 8 8
  if errorlevel 1 exit /b 1
)
nvidia-smi > "%OUT%\nvidia_smi_after.txt" 2>&1
(
  echo SUCCESS: all 64 configuration-runs returned code 0 and correctness PASS.
  echo Validation and statistical conclusions require independent audit of original CSVs.
  echo Finished: %DATE% %TIME%
)>"%OUT%\COMPLETE.txt"
echo DONE: ZIP the entire evidence\formal_paired_v4 directory and upload it.
exit /b 0

:height
set "W=%~1"
set "H="
if "%W%"=="640" set "H=480"
if "%W%"=="960" set "H=540"
if "%W%"=="1280" set "H=720"
if "%W%"=="1600" set "H=900"
if "%W%"=="1920" set "H=1080"
if "%W%"=="2560" set "H=1440"
if "%W%"=="3200" set "H=1800"
if "%W%"=="3840" set "H=2160"
if not defined H (
  echo ERROR: unsupported width %W%.
  exit /b 1
)
exit /b 0

:one
set "R=%~1"
set "RUNW=%~2"
set "RUNH=%~3"
set "BX=%~4"
set "BY=%~5"
set "ID=r%R%_w%RUNW%_h%RUNH%_b%BX%x%BY%"
echo Running %ID% ...
image_rotation_paired_v3.exe --width %RUNW% --height %RUNH% --angle 37 --block-x %BX% --block-y %BY% --warmup 40 --repeats 15 --out "%OUT%\_scratch.bmp" --csv "%OUT%\%ID%_summary.csv" --raw-csv "%OUT%\%ID%_raw.csv" > "%OUT%\%ID%_terminal.txt" 2>&1
if errorlevel 1 (
  type "%OUT%\%ID%_terminal.txt"
  echo ERROR: %ID% failed.
  exit /b 1
)
findstr /C:"PASS: all RGB channels within" "%OUT%\%ID%_terminal.txt" >nul
if errorlevel 1 (
  echo ERROR: %ID% missing correctness PASS.
  exit /b 1
)
findstr /C:"Paired validation: kernel > pipeline by >0.1ms: 0 / 15" "%OUT%\%ID%_terminal.txt" >nul
if errorlevel 1 (
  echo ERROR: %ID% violates paired kernel/pipeline timer check.
  exit /b 1
)
findstr /C:"WARNING:" "%OUT%\%ID%_terminal.txt" >nul
if not errorlevel 1 (
  echo ERROR: %ID% has a diagnostic warning; preserve evidence and investigate.
  exit /b 1
)
if not exist "%OUT%\%ID%_raw.csv" (
  echo ERROR: %ID% raw CSV missing.
  exit /b 1
)
if not exist "%OUT%\%ID%_summary.csv" (
  echo ERROR: %ID% summary CSV missing.
  exit /b 1
)
del "%OUT%\_scratch.bmp" >nul 2>&1
echo PASS: %ID%
exit /b 0
