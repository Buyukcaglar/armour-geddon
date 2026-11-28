@echo off
rem Runs Ghidra headless against the project in build\ghidra.
rem usage: ghidra_headless.cmd <analyzeHeadless args...>
setlocal
if "%GHIDRA_HOME%"=="" set "GHIDRA_HOME=C:\Tools\ghidra_12.2_PUBLIC"
if "%JAVA_HOME%"=="" set "JAVA_HOME=C:\Program Files\Eclipse Adoptium\jdk-25.0.5.8-hotspot"
for %%I in ("%~dp0..") do set "ROOT=%%~fI"
if not exist "%ROOT%\build\ghidra" mkdir "%ROOT%\build\ghidra"
call "%GHIDRA_HOME%\support\analyzeHeadless.bat" "%ROOT%\build\ghidra" ArmourGeddon -scriptPath "%ROOT%\tools\ghidra_scripts" %* < nul
