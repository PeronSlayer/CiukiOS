// Non-yielding engine fixture. SPDX-License-Identifier: MIT
if (WScript.Arguments.length == 0) WScript.Timeout = 1;
if (WScript.Timeout != 1) throw new Error("timeout was not armed");
WScript.Echo("CIUKI WSH JS TIMEOUT ARMED");
while (true) {}
