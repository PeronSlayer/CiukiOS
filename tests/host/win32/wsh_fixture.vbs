' Self-authored Windows 98 WSH/VBScript and Automation fixture. SPDX-License-Identifier: MIT
Option Explicit
Sub Check(value, message)
  If Not value Then Err.Raise 513, "Ciuki WSH fixture", message
End Sub
Class Counter
  Public Total
  Public Sub Add(value)
    Total = Total + value
  End Sub
End Class
Dim count, i, result, caught
Set count = New Counter
count.Total = 0
For i = 1 To 6
  count.Add i
Next
result = count.Total * 6
Check result = 126, "engine evaluation"
On Error Resume Next
Err.Raise 514, "fixture", "expected"
caught = (Err.Number = 514)
Err.Clear
On Error GoTo 0
Check caught And WScript.Arguments.Count = 1, "exceptions or arguments"
Dim fs, path, file, shell, env, key
Set fs = WScript.CreateObject("Scripting.FileSystemObject")
path = fs.BuildPath(WScript.Arguments(0), "wsh-vbs-output.txt")
Set file = fs.CreateTextFile(path, True, False)
file.Write "Ciuki WSH VBScript: 126" & vbCrLf
file.Close
Set file = fs.OpenTextFile(path, 1, False, 0)
Check file.ReadAll = "Ciuki WSH VBScript: 126" & vbCrLf, "filesystem Automation"
file.Close
Set shell = WScript.CreateObject("WScript.Shell")
Set env = shell.Environment("PROCESS")
env("CIUKI_WSH_FIXTURE") = "woof"
Check shell.ExpandEnvironmentStrings("%CIUKI_WSH_FIXTURE%") = "woof", "environment Automation"
Check Len(shell.ExpandEnvironmentStrings("<%CIUKI_WSH_FIXTURE%>")) = 6, "expanded string length"
Dim variable, seen, folder, shortcut, url
seen = False
For Each variable In env
  If variable = "CIUKI_WSH_FIXTURE=woof" Then seen = True
Next
Check seen And env.Count = env.length, "environment enumeration"
Check shell.SpecialFolders.Count = shell.SpecialFolders.length, "special folder count"
For Each folder In shell.SpecialFolders
  Check InStr(folder, ":") = 2 Or folder = "", "special folder paths"
Next
Set shortcut = shell.CreateShortcut(fs.BuildPath(WScript.Arguments(0), "wsh-vbs-shortcut.lnk"))
shortcut.TargetPath = WScript.FullName
shortcut.Description = "Ciuki WSH fixture"
shortcut.Hotkey = "ALT+CTRL+F12"
shortcut.Save
Set shortcut = shell.CreateShortcut(shortcut.FullName)
Check shortcut.Description = "Ciuki WSH fixture" And shortcut.Hotkey = "ALT+CTRL+F12", "shortcut persistence"
Set url = shell.CreateShortcut(fs.BuildPath(WScript.Arguments(0), "wsh-vbs-site.url"))
url.TargetPath = "http://www.example.com/"
url.Save
Set url = shell.CreateShortcut(url.FullName)
Check url.TargetPath = "http://www.example.com/", "URL shortcut persistence"
key = "HKCU\Software\CiukiOS\WSHFixtureVBS\"
shell.RegWrite key & "Answer", 126, "REG_DWORD"
Check shell.RegRead(key & "Answer") = 126, "registry Automation"
shell.RegDelete key
env.Remove "CIUKI_WSH_FIXTURE"
WScript.Timeout = 30
Check WScript.Timeout = 30, "host timeout property"
WScript.Timeout = 0
WScript.Echo "CIUKI WSH VBS PASS 126"
WScript.Quit 0
