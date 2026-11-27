' Non-yielding engine fixture. SPDX-License-Identifier: MIT
If WScript.Arguments.Count = 0 Then WScript.Timeout = 1
If WScript.Timeout <> 1 Then Err.Raise 513, "fixture", "timeout was not armed"
WScript.Echo "CIUKI WSH VBS TIMEOUT ARMED"
Do
Loop
