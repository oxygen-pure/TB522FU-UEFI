@echo off
set LOG=C:\Windows\Temp\mjt_setupcomplete.log
mkdir C:\Windows\Temp >nul 2>&1
echo === mojito ufs28 setupcomplete %DATE% %TIME% === > "%LOG%"
certutil -addstore -f Root C:\Windows\System32\drivers\mojito_touch\mjt.crt >> "%LOG%" 2>&1
certutil -addstore -f TrustedPublisher C:\Windows\System32\drivers\mojito_touch\mjt.crt >> "%LOG%" 2>&1
pnputil /add-driver C:\Windows\System32\drivers\mojito_touch\mojito_touch.inf /install >> "%LOG%" 2>&1
pnputil /enum-devices /class HIDClass >> "%LOG%" 2>&1
reg query HKLM\SYSTEM\CurrentControlSet\Services\mojito_touch\Status >> "%LOG%" 2>&1
bcdedit /enum {current} >> "%LOG%" 2>&1
exit /b 0
