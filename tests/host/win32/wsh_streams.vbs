' fx-gap61 G3 (AX-14): the common cscript idioms with the standard streams.
WScript.StdOut.WriteLine "vbs stdout"
WScript.StdOut.Write "no newline"
WScript.StdOut.WriteLine ""
WScript.StdErr.WriteLine "vbs stderr"
Dim line
Do While Not WScript.StdIn.AtEndOfStream
  line = WScript.StdIn.ReadLine
  WScript.StdOut.WriteLine "echo: " & line
Loop
WScript.StdOut.WriteLine "VBS STREAMS DONE"
