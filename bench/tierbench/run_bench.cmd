@echo off
rem Tier bench queue (8v8 and 4v4) for Windows.
rem   run_bench.cmd <slots> <machine 1..4> [more run_bench.py options]
rem   e.g. run_bench.cmd 2 1
rem Ctrl-C once: the runner sends "quit" to its games and waits for them.
setlocal
set "HERE=%~dp0"
if "%~2"=="" (
  echo usage: run_bench.cmd ^<slots^> ^<machine 1..4^> [options]
  exit /b 2
)
set "SLOTS=%~1"
set "MACHINE=%~2"
shift
shift
set "REST="
:more
if "%~1"=="" goto run
set "REST=%REST% %1"
shift
goto more
:run
set "PY=py -3"
where py >nul 2>nul || set "PY=python"
%PY% "%HERE%run_bench.py" --slots %SLOTS% --machine %MACHINE% --of 4 %REST%
