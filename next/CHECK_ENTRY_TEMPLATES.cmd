@echo off
setlocal
for %%M in (NASDAQ NYSE AMEX) do for %%R in (ARCA_ARCX EDGA_ROUT) do "%SystemRoot%\System32\WindowsPowerShell\v1.0\powershell.exe" -NoProfile -NonInteractive -ExecutionPolicy RemoteSigned -File "%~dp0Live\probe_ppro_templates.ps1" -CheckEntry -Market %%M -EntryRoute %%R
"%SystemRoot%\System32\WindowsPowerShell\v1.0\powershell.exe" -NoProfile -NonInteractive -ExecutionPolicy RemoteSigned -File "%~dp0Live\probe_ppro_templates.ps1" -CheckEntry -Market NASDAQ+NYSE -EntryRoute EDGA_ROUT
echo Read only. Permissions and fills not verified.
pause
