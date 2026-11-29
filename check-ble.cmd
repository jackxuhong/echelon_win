@echo off
rem Run on the tablet AFTER pairing the bike. Shows the BLE devices and GATT services Windows enumerated.
rem 0BF669F1-45F2-11E7-9598-0800200C9A66 is Echelon's data service (check it against the phone app's UUID).
powershell -NoProfile -ExecutionPolicy Bypass -Command "$d = Get-WmiObject Win32_PnPEntity | Where-Object { $_.DeviceID -like 'BTHLE*' }; $d | Sort-Object DeviceID | Format-List Name,Status,DeviceID; if ($d | Where-Object { $_.DeviceID -like '*0BF669F1*' -and $_.Status -eq 'OK' }) { 'PASS: Echelon GATT service is enumerated and OK' } else { 'FAIL: Echelon GATT service not found (or not OK)' }"
pause
