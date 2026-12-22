Set sh = CreateObject("WScript.Shell")
sh.Run "schtasks.exe /run /tn ""MojitoChargeLimitUI""", 0, False
