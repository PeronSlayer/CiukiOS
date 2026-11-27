// Self-authored Windows 98 WSH/JScript and Automation fixture. SPDX-License-Identifier: MIT
function check(value, message) { if (!value) throw new Error(message); }
function adder(x) { return function(y) { return x + y; }; }
var total = 0;
for (var i = 1; i <= 6; ++i) total += i;
check(total == 21 && adder(total)(21) == 42 && eval("6 * 7") == 42, "engine evaluation");
check(/wo+f/i.test("WOOF"), "regular expression");
var caught = false;
try { throw new Error("expected"); } catch (e) { caught = e.message == "expected"; }
check(caught && WScript.Arguments.length == 1, "exceptions or arguments");
var fs = WScript.CreateObject("Scripting.FileSystemObject");
var path = fs.BuildPath(WScript.Arguments(0), "wsh-js-output.txt");
var file = fs.CreateTextFile(path, true, false);
file.Write("Ciuki WSH JScript: 42\r\n");
file.Close();
file = fs.OpenTextFile(path, 1, false, 0);
check(file.ReadAll() == "Ciuki WSH JScript: 42\r\n", "filesystem Automation");
file.Close();
var shell = WScript.CreateObject("WScript.Shell");
var env = shell.Environment("PROCESS");
// Microsoft's WshEnvironment sample assigns through the default member.
env("CIUKI_WSH_FIXTURE") = "woof";
check(shell.ExpandEnvironmentStrings("%CIUKI_WSH_FIXTURE%") == "woof", "environment Automation");
check(shell.ExpandEnvironmentStrings("<%CIUKI_WSH_FIXTURE%>").length == 6, "expanded string length");
function assignLocal(collection) { collection("CIUKI_WSH_LOCAL") = "bark"; return collection("CIUKI_WSH_LOCAL"); }
check(assignLocal(env) == "bark", "assignment to a call on a local");
var holder = { values: env };
holder.values("CIUKI_WSH_LOCAL") += "!";
check(env("CIUKI_WSH_LOCAL") == "bark!", "compound assignment to a call on an object member");
env.Remove("CIUKI_WSH_LOCAL");
var refused = false;
try { eval("adder(1)(2) = 3"); } catch (e) { refused = e instanceof Error; }
try { eval("check(1) = 2"); } catch (e) { refused = refused && e instanceof Error; }
check(refused, "assignment to a JScript call result is refused");
var seen = false;
for (var vars = new Enumerator(env); !vars.atEnd(); vars.moveNext()) {
    if (vars.item() == "CIUKI_WSH_FIXTURE=woof") seen = true;
}
// Count is a method (IDL [id] without propget); JScript uses length or Count().
check(seen && env.Count() == env.length, "environment enumeration");
check(shell.SpecialFolders.Count() == shell.SpecialFolders.length && shell.SpecialFolders("Fonts").length > 0, "special folders");
var folders = new Enumerator(shell.SpecialFolders);
check(!folders.atEnd() && folders.item().indexOf(":") == 1, "special folder enumeration returns paths");
var shortcutPath = fs.BuildPath(WScript.Arguments(0), "wsh-js-shortcut.lnk");
var shortcut = shell.CreateShortcut(shortcutPath);
shortcut.TargetPath = WScript.FullName;
shortcut.Arguments = "//nologo";
shortcut.Description = "Ciuki WSH fixture";
shortcut.Hotkey = "ALT+CTRL+F12";
shortcut.WorkingDirectory = WScript.Arguments(0);
shortcut.Save();
shortcut = shell.CreateShortcut(shortcutPath);
check(shortcut.Description == "Ciuki WSH fixture" && shortcut.Arguments == "//nologo" && shortcut.Hotkey == "ALT+CTRL+F12", "shortcut persistence");
check(shortcut.TargetPath.length > 0 && shortcut.FullName.length > 0, "shortcut target and full name");
// fx-bc-net7: a ".url" path is a WshUrlShortcut that keeps its own URL.
var urlPath = fs.BuildPath(WScript.Arguments(0), "wsh-js-site.url");
var url = shell.CreateShortcut(urlPath);
check(url.TargetPath == "" && url.FullName == urlPath, "new URL shortcut");
url.TargetPath = "http://www.example.com/ciuki?a=1&b=2";
url.Save();
url = shell.CreateShortcut(urlPath);
check(url.TargetPath == "http://www.example.com/ciuki?a=1&b=2", "URL shortcut persistence");
var urlText = fs.OpenTextFile(urlPath, 1).ReadAll();
check(urlText.indexOf("[InternetShortcut]") == 0 && urlText.indexOf("URL=http://www.example.com/ciuki?a=1&b=2") > 0, "InternetShortcut file");
var network = WScript.CreateObject("WScript.Network");
check(network.ComputerName.length > 0 && network.ComputerName.indexOf("\0") == -1, "computer identity BSTR");
var key = "HKCU\\Software\\CiukiOS\\WSHFixtureJS\\";
shell.RegWrite(key + "Answer", 42, "REG_DWORD");
shell.RegWrite(key + "Text", "woof", "REG_SZ");
check(shell.RegRead(key + "Answer") == 42 && shell.RegRead(key + "Text") == "woof", "registry Automation");
shell.RegDelete(key);
env.Remove("CIUKI_WSH_FIXTURE");
WScript.Timeout = 30;
check(WScript.Timeout == 30, "host timeout property");
WScript.Timeout = 0;
WScript.Echo("CIUKI WSH JS PASS 42");
WScript.Quit(0);
