@echo off
setlocal EnableExtensions EnableDelayedExpansion
rem FIT3143 Applied #2 - Resume formal paired v4 without discarding existing measurements.
rem Place beside image_rotation_paired_v3.cu, image_rotation_paired_v3.exe.
rem Preserves existing raw/summary/terminal data; never overwrites a completed run.
rem Diagnostic CPU drift warnings are flagged for review, NOT silently discarded.
rem Correctness / paired-timing failures still stop the collection.

cd /d "%~dp0"
set "OUT=evidence\formal_paired_v4"
set "WARNINGS=%OUT%\WARNINGS_FOR_REVIEW.txt"

if not exist "%OUT%\protocol.txt" (
  echo ERROR: Original %OUT%\protocol.txt missing. Do not use resume on a new experiment.
  exit /b 1
)
if not exist "image_rotation_paired_v3.cu" (
  echo ERROR: image_rotation_paired_v3.cu not found beside resume script.
  exit /b 1
)
if not exist "image_rotation_paired_v3.exe" (
  echo ERROR: image_rotation_paired_v3.exe missing. Restore the original compiled executable.
  exit /b 1
)
if not exist "%OUT%\source_sha256.txt" (
  echo ERROR: Original source hash missing. Stop to protect provenance.
  exit /b 1
)
if not exist "%OUT%\executable_sha256.txt" (
  echo ERROR: Original executable hash missing. Stop to protect provenance.
  exit /b 1
)
where certutil >nul 2>&1
if errorlevel 1 (
  echo ERROR: certutil unavailable; cannot verify original source and executable.
  exit /b 1
)
where fc >nul 2>&1
if errorlevel 1 (
  echo ERROR: fc unavailable; cannot verify original hashes.
  exit /b 1
)

rem Same command and relative filenames as original run, to preserve certutil format.
certutil -hashfile image_rotation_paired_v3.cu SHA256 > "%OUT%\resume_source_sha256_check.txt" 2>&1
if errorlevel 1 exit /b 1
fc /B "%OUT%\source_sha256.txt" "%OUT%\resume_source_sha256_check.txt" >nul
if errorlevel 1 (
  echo ERROR: Source differs from original formal v4. Do not merge different code versions.
  exit /b 1
)
certutil -hashfile image_rotation_paired_v3.exe SHA256 > "%OUT%\resume_executable_sha256_check.txt" 2>&1
if errorlevel 1 exit /b 1
fc /B "%OUT%\executable_sha256.txt" "%OUT%\resume_executable_sha256_check.txt" >nul
if errorlevel 1 (
  echo ERROR: Executable differs from original formal v4. Restore original .exe.
  exit /b 1
)

set /a EXISTING=0
set /a NEW=0
set /a FLAGGED=0
> "%WARNINGS%" echo Formal paired v4: diagnostics flagged for later review. No measurements were deleted.
echo Original v4 source and executable hashes MATCH. Resuming safely.
echo Existing runs will be checked and skipped; missing runs will be executed.
echo NOTE: A diagnostic CPU drift warning will be preserved and flagged, not hidden.

for %%W in (640 960 1280 1600 1920 2560 3200 3840) do (
  call :height %%W
  if errorlevel 1 exit /b 1
  call :one 1 %%W !H! 8 8
  if errorlevel 1 exit /b 1
  call :one 1 %%W !H! 16 16
  if errorlevel 1 exit /b 1
  call :one 1 %%W !H! 32 8
  if errorlevel 1 exit /b 1
  call :one 1 %%W !H! 32 16
  if errorlevel 1 exit /b 1
)
if not exist "%OUT%\nvidia_smi_between.txt" nvidia-smi > "%OUT%\nvidia_smi_between.txt" 2>&1

for %%W in (3840 3200 2560 1920 1600 1280 960 640) do (
  call :height %%W
  if errorlevel 1 exit /b 1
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
set /a TOTAL=EXISTING+NEW
if not "!TOTAL!"=="64" (
  echo ERROR: Expected 64 configuration-runs, counted !TOTAL!.
  exit /b 1
)
(
 echo COLLECTED: !TOTAL! configuration-runs, !EXISTING! preserved existing, !NEW! newly measured.
 echo DIAGNOSTIC WARNING RUNS: !FLAGGED!; review warnings file and raw data.
 echo Source and executable hashes matched the original collection at resume start.
 echo Every run checked for CPU/GPU correctness and paired GPU timer consistency.
 echo Diagnostic warnings have NOT been deleted or automatically accepted for final plots.
 echo The earlier CPU drift warning remains part of the evidence.
 echo Completion time: %DATE% %TIME%
)>"%OUT%\RESUMED_COLLECTION_COMPLETE.txt"
echo.
echo DONE: 64 runs collected; !EXISTING! existing, !NEW! new, !FLAGGED! with diagnostic warnings.
echo Review: "%WARNINGS%"
echo ZIP the entire evidence\formal_paired_v4 folder and upload it for independent audit.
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
  echo ERROR: Unsupported width %W%.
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
if exist "%OUT%\%ID%_terminal.txt" (
  if not exist "%OUT%\%ID%_summary.csv" (
    echo ERROR: %ID% has a terminal log but no summary. Preserve and inspect first.
    exit /b 1
  )
  if not exist "%OUT%\%ID%_raw.csv" (
    echo ERROR: %ID% has a terminal log but no raw data. Preserve and inspect first.
    exit /b 1
  )
  call :validate
  if errorlevel 1 exit /b 1
  set /a EXISTING+=1
  echo SKIP existing: %ID%
  exit /b 0
)
if exist "%OUT%\%ID%_summary.csv" (
  echo ERROR: %ID% has a summary but no log. Preserve and inspect first.
  exit /b 1
)
if exist "%OUT%\%ID%_raw.csv" (
  echo ERROR: %ID% has raw data but no log. Preserve and inspect first.
  exit /b 1
)

echo Running missing: %ID% ...
image_rotation_paired_v3.exe --width %RUNW% --height %RUNH% --angle 37 --block-x %BX% --block-y %BY% --warmup 40 --repeats 15 --out "%OUT%\_scratch.bmp" --csv "%OUT%\%ID%_summary.csv" --raw-csv "%OUT%\%ID%_raw.csv" > "%OUT%\%ID%_terminal.txt" 2>&1
if errorlevel 1 (
  type "%OUT%\%ID%_terminal.txt"
  echo ERROR: %ID% executable returned failure. Keep all evidence for debugging.
  exit /b 1
)
if not exist "%OUT%\%ID%_summary.csv" (
  echo ERROR: Missing %ID% summary file.
  exit /b 1
)
if not exist "%OUT%\%ID%_raw.csv" (
  echo ERROR: Missing %ID% raw file.
  exit /b 1
)
call :validate
if errorlevel 1 exit /b 1
del "%OUT%\_scratch.bmp" >nul 2>&1
set /a NEW+=1
echo RECORDED: %ID%
exit /b 0

:validate
findstr /C:"PASS: all RGB channels within" "%OUT%\%ID%_terminal.txt" >nul
if errorlevel 1 (
  echo ERROR: %ID% is missing CPU/GPU correctness PASS.
  exit /b 1
)
findstr /C:"Paired validation: kernel > pipeline by >0.1ms: 0 / 15" "%OUT%\%ID%_terminal.txt" >nul
if errorlevel 1 (
  echo ERROR: %ID% violates paired GPU timer check.
  exit /b 1
)
findstr /C:"WARNING:" "%OUT%\%ID%_terminal.txt" >nul
if not errorlevel 1 (
  echo WARNING preserved: %ID% -- check CPU drift and raw trials.
  >> "%WARNINGS%" echo %ID% -- diagnostic warning, not cleared for final speedup claim.
  set /a FLAGGED+=1
)
exit /b 0
