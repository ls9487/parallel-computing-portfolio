@echo off
setlocal EnableExtensions DisableDelayedExpansion
cd /d "%~dp0"
set "OUT=%CD%\evidence\ab_timing_controlled"

if not exist "image_rotation_paired_v3.cu" (
  echo ERROR: image_rotation_paired_v3.cu not found beside this script.
  exit /b 1
)
if not exist "image_rotation_transfer_probe_v5.cu" (
  echo ERROR: image_rotation_transfer_probe_v5.cu not found beside this script.
  exit /b 1
)
if exist "%OUT%" (
  echo ERROR: %OUT% already exists. To preserve evidence, script refuses to overwrite it.
  exit /b 1
)
mkdir "%OUT%" || exit /b 1

(
 echo controlled A/B protocol
 echo v3 paired-pipeline versus v5 staged-pipeline; identical rotation kernel but different synchronization protocols.
 echo Same input dimensions, angle=37, block=16x16, warmups=40, repetitions=15.
 echo 1080p: v3-v5-v5-v3. 4K: v5-v3-v3-v5.
 echo Compile originals from source with nvcc -std=c++17 -O2 -arch=sm_89.
 echo v3 has CPU before/after phases; v5 uses correctness-only CPU reference, so workload outside measured phase differs.
 echo No source changes. Do not interpret the observed differences as proof of a causal mechanism.
 echo All results recorded as independent runs; disk output generated after timing is reused per resolution.
) > "%OUT%\PROTOCOL.txt"

nvcc --version > "%OUT%\cuda_version.txt" 2>&1
nvidia-smi > "%OUT%\gpu_before.txt" 2>&1

 echo Compiling v3 ...
nvcc -std=c++17 -O2 -arch=sm_89 "image_rotation_paired_v3.cu" -o "ab_paired_v3.exe" > "%OUT%\compile_v3.txt" 2>&1
if errorlevel 1 (type "%OUT%\compile_v3.txt" & echo ERROR: v3 compile failed. & exit /b 1)
 echo Compiling v5 ...
nvcc -std=c++17 -O2 -arch=sm_89 "image_rotation_transfer_probe_v5.cu" -o "ab_transfer_v5.exe" > "%OUT%\compile_v5.txt" 2>&1
if errorlevel 1 (type "%OUT%\compile_v5.txt" & echo ERROR: v5 compile failed. & exit /b 1)

certutil -hashfile "image_rotation_paired_v3.cu" SHA256 > "%OUT%\source_v3_sha256.txt" 2>&1
certutil -hashfile "image_rotation_transfer_probe_v5.cu" SHA256 > "%OUT%\source_v5_sha256.txt" 2>&1
certutil -hashfile "ab_paired_v3.exe" SHA256 > "%OUT%\exe_v3_sha256.txt" 2>&1
certutil -hashfile "ab_transfer_v5.exe" SHA256 > "%OUT%\exe_v5_sha256.txt" 2>&1

echo Testing 1080p in A-B-B-A order ...
call :run one_1080_v3 1920 1080 v3 || exit /b 1
call :run two_1080_v5 1920 1080 v5 || exit /b 1
call :run three_1080_v5 1920 1080 v5 || exit /b 1
call :run four_1080_v3 1920 1080 v3 || exit /b 1

echo Testing 4K in B-A-A-B order ...
call :run one_4k_v5 3840 2160 v5 || exit /b 1
call :run two_4k_v3 3840 2160 v3 || exit /b 1
call :run three_4k_v3 3840 2160 v3 || exit /b 1
call :run four_4k_v5 3840 2160 v5 || exit /b 1

nvidia-smi > "%OUT%\gpu_after.txt" 2>&1
if exist "%OUT%\scratch_1080.bmp" del "%OUT%\scratch_1080.bmp"
if exist "%OUT%\scratch_4k.bmp" del "%OUT%\scratch_4k.bmp"
echo 8 / 8 runs completed. > "%OUT%\COMPLETE.txt"
echo SUCCESS: evidence saved to "%OUT%"
echo Next: python analyze_ab_timing.py "%OUT%"
echo Then ZIP the entire evidence\ab_timing_controlled directory.
exit /b 0

:run
set "CASE=%~1"
set "W=%~2"
set "H=%~3"
set "VER=%~4"
if /I "%VER%"=="v3" (
  set "APP=ab_paired_v3.exe"
) else (
  set "APP=ab_transfer_v5.exe"
)
set "BMP=%OUT%\scratch_4k.bmp"
if "%W%"=="1920" set "BMP=%OUT%\scratch_1080.bmp"
echo Running %CASE% ...
"%APP%" --width %W% --height %H% --angle 37 --block-x 16 --block-y 16 --warmup 40 --repeats 15 --csv "%OUT%\%CASE%_summary.csv" --raw-csv "%OUT%\%CASE%_raw.csv" --out "%BMP%" > "%OUT%\%CASE%_terminal.txt" 2>&1
if errorlevel 1 ( echo ERROR: %CASE% failed. Review terminal.txt. & exit /b 1 )
if /I "%VER%"=="v3" (
 findstr /L /C:"PASS: all RGB channels within +/-1." "%OUT%\%CASE%_terminal.txt" >nul
) else (
 findstr /L /C:"PASS: correctness +/-1; coherent staged timing." "%OUT%\%CASE%_terminal.txt" >nul
)
if errorlevel 1 ( echo ERROR: %CASE% has no expected PASS line. & exit /b 1 )
if not exist "%OUT%\%CASE%_raw.csv" (echo ERROR: %CASE% has no raw CSV. & exit /b 1)
echo PASS: %CASE%
exit /b 0
