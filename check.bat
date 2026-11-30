@echo off
rem Runs every check: the C++ build, then AnalyzerTest (loads Inspector Test FX and checks what Inspector measures).
rem Run it before pushing.
rem Full paths everywhere: some shells (NoDefaultCurrentDirectoryInExePath) do not run programs from the current folder.
setlocal
cd /d "%~dp0"

echo === Build
call "%~dp0build.bat" || exit /b 1

echo === Analyzer checks
"%~dp0build\AnalyzerTest_artefacts\Release\AnalyzerTest.exe" "%~dp0." || exit /b 1

echo === All checks passed
