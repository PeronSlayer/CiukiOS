// Script error report fixture. SPDX-License-Identifier: MIT
var environment = WScript.CreateObject("WScript.Shell").Environment("PROCESS");
WScript.Echo("CIUKI WSH JS ERROR " + environment.Count);
