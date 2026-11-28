@echo off
setlocal EnableExtensions
cd /d "%~dp0"
if not exist "image_rotation_transfer_probe_v5.cu" (
  echo ERROR: image_rotation_transfer_probe_v5.cu must be beside this script.
  exit /b 1
)
if exist "evidence\transfer_probe_v5" (
  echo ERROR: evidence\transfer_probe_v5 already exists. Preserve the old results and rename that folder before a new collection.
  exit /b 1
)
mkdir "evidence\transfer_probe_v5" || exit /b 1
set "O=evidence\transfer_probe_v5"
echo Compiling independent transfer timing probe...
nvcc -std=c++17 -O2 -arch=sm_89 image_rotation_transfer_probe_v5.cu -o image_rotation_transfer_probe_v5.exe > "%O%\compile_log.txt" 2>&1
if errorlevel 1 (
  type "%O%\compile_log.txt"
  echo ERROR: compilation failed.
  exit /b 1
)
call :run 01_1080p 1920 1080
if errorlevel 1 exit /b 1
call :run 02_4k 3840 2160
if errorlevel 1 exit /b 1
call :run 03_4k 3840 2160
if errorlevel 1 exit /b 1
call :run 04_1080p 1920 1080
if errorlevel 1 exit /b 1
nvcc --version > "%O%\cuda_version.txt" 2>&1
nvidia-smi > "%O%\nvidia_smi.txt" 2>&1
certutil -hashfile image_rotation_transfer_probe_v5.cu SHA256 > "%O%\source_sha256.txt" 2>&1
certutil -hashfile image_rotation_transfer_probe_v5.exe SHA256 > "%O%\exe_sha256.txt" 2>&1
(
  echo ALL FOUR RUNS COMPLETED. Source v5 is a new, explicitly synchronized measurement protocol.
  echo It must not be pooled with Formal Paired v4 timings.
) > "%O%\COMPLETE.txt"
echo.
echo SUCCESS: 4 runs complete. ZIP the entire "%O%" folder and send it for review.
exit /b 0

:run
set "TAG=%~1"
set "W=%~2"
set "H=%~3"
echo Running %TAG% with 40 warmups and 30 recorded repetitions...
image_rotation_transfer_probe_v5.exe --width %W% --height %H% --angle 37 --block-x 16 --block-y 16 --warmup 40 --repeats 30 --csv "%O%\%TAG%_summary.csv" --raw-csv "%O%\%TAG%_raw.csv" --out "%O%\%TAG%_temp.bmp" > "%O%\%TAG%_terminal.txt" 2>&1
if errorlevel 1 (
  type "%O%\%TAG%_terminal.txt"
  echo ERROR: %TAG% did not complete.
  exit /b 1
)
findstr /C:"PASS: correctness +/-1; coherent staged timing." "%O%\%TAG%_terminal.txt" >nul
if errorlevel 1 (
  type "%O%\%TAG%_terminal.txt"
  echo ERROR: Missing validation PASS in %TAG% log.
  exit /b 1
)
if exist "%O%\%TAG%_temp.bmp" del "%O%\%TAG%_temp.bmp"
echo PASS: %TAG%
exit /b 0
