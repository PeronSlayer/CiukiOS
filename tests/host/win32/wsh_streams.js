// fx-gap61 G3 (AX-14): WScript.StdIn/StdOut/StdErr, FileSystemObject text streams and WshExec pipes.
// cscript //nologo wsh_streams.js <folder>   (standard input: four lines)
var out = WScript.StdOut, err = WScript.StdErr, inp = WScript.StdIn;
out.WriteLine("CIUKI STDOUT line");
out.Write("abc"); out.WriteLine("def");
out.WriteBlankLines(1);
WScript.Echo("stdout line=" + out.Line + " col=" + out.Column);
err.WriteLine("CIUKI STDERR line");
WScript.Echo("first=" + inp.ReadLine());
WScript.Echo("atend=" + inp.AtEndOfStream);
inp.Skip(5);
WScript.Echo("read=" + inp.Read(5));
WScript.Echo("eol=" + inp.AtEndOfLine);
inp.SkipLine();
WScript.Echo("all=" + inp.ReadAll().replace(/\r\n/g, "|"));
WScript.Echo("atend2=" + inp.AtEndOfStream + " stdinline=" + inp.Line + " col=" + inp.Column);

var fso = new ActiveXObject("Scripting.FileSystemObject");
var path = WScript.Arguments(0) + "\\streams.txt";
var w = fso.CreateTextFile(path, true);
w.Write("ab"); w.WriteLine("cd"); w.WriteBlankLines(2); w.Write("x");
WScript.Echo("wline=" + w.Line + " wcol=" + w.Column);
w.Close();
var r = fso.OpenTextFile(path, 1);
var l1 = r.ReadLine();
WScript.Echo("r1=" + l1 + " line=" + r.Line + " col=" + r.Column + " eol=" + r.AtEndOfLine);
r.SkipLine();
WScript.Echo("after skipline line=" + r.Line);
r.Skip(2);
WScript.Echo("after skip line=" + r.Line + " col=" + r.Column + " eol=" + r.AtEndOfLine);
WScript.Echo("last=" + r.Read(1) + " col=" + r.Column + " atend=" + r.AtEndOfStream);
r.Close();

var shell = new ActiveXObject("WScript.Shell");
var exec1 = shell.Exec("cmd.exe /c echo exec-output");
WScript.Echo("exec=" + exec1.StdOut.ReadAll().replace(/\s+$/, ""));
var exec2 = shell.Exec("cmd.exe /c echo line-one& echo line-two");
var e1 = exec2.StdOut.ReadLine();
var e2 = exec2.StdOut.ReadLine();
WScript.Echo("exec lines=" + e1.replace(/\s+$/, "") + "|" + e2.replace(/\s+$/, "") + " atend=" + exec2.StdOut.AtEndOfStream);
WScript.Echo("CIUKI STREAMS DONE");
