@echo off
setlocal EnableExtensions DisableDelayedExpansion
cd /d "%~dp0"
set "OUT=%CD%\evidence\nsight_profiling"
set "NSYS=nsys"
where nsys >nul 2>&1
if errorlevel 1 (
  set "NSYS="
  for /d %%D in ("C:\Program Files\NVIDIA Corporation\Nsight Systems*") do if exist "%%~fD\target-windows-x64\nsys.exe" set "NSYS=%%~fD\target-windows-x64\nsys.exe"
)
if "%NSYS%"=="" (
  echo ERROR: NVIDIA Nsight Systems command line tool nsys.exe not found.
  echo Install Nsight Systems for Windows from: https://developer.nvidia.com/nsight-systems/get-started
  echo Or add the containing folder of nsys.exe to PATH; run where nsys.
  exit /b 2
)
if exist "%OUT%" (echo ERROR: %OUT% exists; will not overwrite. & exit /b 1)
if not exist "image_rotation_optimization_v6.cu" (echo ERROR: v6 source not beside script. & exit /b 1)
if not exist "image_rotation_transfer_probe_v5.cu" (echo ERROR: v5 include dependency not beside script. & exit /b 1)
mkdir "%OUT%" || exit /b 1
"%NSYS%" --version > "%OUT%\nsys_version.txt" 2>&1
nvidia-smi > "%OUT%\gpu_before.txt" 2>&1
(
 echo Nsight Systems v6 GPU timeline. NOT an uninstrumented performance benchmark.
 echo warmup=0 and repetitions=1 deliberately expose exactly one 16-frame batch per mode.
 echo Mode execution order in source: pageable sync [0], pre-pinned sync [1], pre-pinned 2-stream [2].
 echo Look for H2D, kernel and D2H activities in default stream and two non-default streams.
 echo Overlap requires actual intersecting GPU activity intervals, not simply use of cudaMemcpyAsync.
 echo Nsight injection/tracing changes timing; do not compare these times with the v6 unprofiled throughput figures.
) > "%OUT%\PROTOCOL.txt"
echo Compiling original v6 source, no instrumentation changes ...
nvcc -std=c++17 -O2 -arch=sm_89 "image_rotation_optimization_v6.cu" -o "nsight_optimization_v6.exe" > "%OUT%\compile_v6.txt" 2>&1
if errorlevel 1 (type "%OUT%\compile_v6.txt" & echo ERROR: v6 compile failed. & exit /b 1)
certutil -hashfile "image_rotation_optimization_v6.cu" SHA256 > "%OUT%\v6_source_sha256.txt" 2>&1
certutil -hashfile "image_rotation_transfer_probe_v5.cu" SHA256 > "%OUT%\v5_dep_sha256.txt" 2>&1

call :profile 1080 1920 1080 || exit /b 1
call :profile 4k 3840 2160 || exit /b 1

echo DONE: Nsight reports ready. > "%OUT%\COMPLETE.txt"
echo Open the *.nsys-rep files in Nsight Systems GUI, inspect CUDA memory-copy and kernel timelines.
echo Please take screenshots with device timeline, stream labels and time scale clearly visible.
echo ZIP the evidence\nsight_profiling folder including the *.nsys-rep reports and logs.
exit /b 0

:profile
set "LABEL=%~1"
set "W=%~2"
set "H=%~3"
echo Profiling %LABEL% ...
"%NSYS%" profile --trace=cuda --sample=none --cpuctxsw=none --output="%OUT%\nsight_%LABEL%" "nsight_optimization_v6.exe" --width %W% --height %H% --angle 37 --block-x 16 --block-y 16 --warmup 0 --repeats 1 > "%OUT%\%LABEL%_profile_console.txt" 2>&1
if errorlevel 1 ( type "%OUT%\%LABEL%_profile_console.txt" & echo ERROR: Nsight profile failed. & exit /b 1 )
if not exist "%OUT%\nsight_%LABEL%.nsys-rep" (echo ERROR: Nsight did not produce .nsys-rep file. & exit /b 1)
findstr /L /C:"PASS: all three modes match serial CPU reference" "%OUT%\%LABEL%_profile_console.txt" >nul
if errorlevel 1 (echo WARNING: expected CUDA correctness PASS not found in profile console; please inspect output.)
"%NSYS%" stats --report cuda_gpu_kern_sum,cuda_gpu_mem_time_sum "%OUT%\nsight_%LABEL%.nsys-rep" > "%OUT%\%LABEL%_stats.txt" 2>&1
if errorlevel 1 (echo WARNING: Nsight stats export unavailable; timeline report is still saved.)
echo PASS: %LABEL% trace generated
exit /b 0
