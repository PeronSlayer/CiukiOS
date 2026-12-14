/* SPDX-License-Identifier: MIT
 * CiukiOS Help topics (English UI copy) and the topic model: lookup, index
 * and full-text search. The dedication text is the owner's approved 0.8
 * wording (src/apps/about.c on legacy-0.8). Program topics are keyed by the
 * program name in /Programs (the argument of du_help_topic). */
#include "help.h"
#include "l10n.h"
#include "../hwreport/report_destination.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

const struct help_topic help_topics[] = {
{"welcome", N_("Welcome to CiukiOS"), NULL,
 N_("welcome;CiukiOS;Ciuki;dedication;overview"),
N_("Welcome to CiukiOS\n"
"\n"
"Welcome to CiukiOS - Classic computing, one woof at a time.\n"
"\n"
"CiukiOS is a retro gaming operating system for PCs of the late\n"
"1990s and early 2000s and for their emulated twins. It boots its\n"
"own 32-bit kernel, runs native programs on a POSIX-like interface,\n"
"and keeps DOS programs and games in virtual machines shown in\n"
"desktop windows.\n"
"\n"
"Choose a topic on the Contents tab, look a word up on the Index\n"
"tab, or search the whole of Help on the Search tab. Press F1 in\n"
"any program to see the topic about that program. Use File > Open\n"
"to read any text file.\n"
"\n"
"CiukiOS is dedicated to Ciuki, the dog of the boot screen and of\n"
"the logo.\n")},

/* ---- Using CiukiOS ---- */
{"start", N_("Getting started"), NC_("help book", "Using CiukiOS"),
 N_("Start menu;windows;taskbar;close box;title bar;programs menu"),
N_("Getting started\n"
"\n"
"1. Click Start at the left of the taskbar, or press the Windows\n"
"   key or Ctrl+Esc, to open the Start menu. It lists Programs,\n"
"   Documents, Settings, Help, Run and Shut Down.\n"
"2. Click a program to open it in a window. Each open window has a\n"
"   button on the taskbar; click it to bring the window to the\n"
"   front, or to minimize it again.\n"
"3. Drag a window by its title bar. The close box in the title bar\n"
"   closes it; programs with unsaved work ask first.\n"
"4. Files shows your documents and the system disk. In CiukiOS,\n"
"   System holds Applications, Settings, Assets and Licenses.\n"
"5. Click Start, then Shut Down, before switching the computer off.\n")},
{"desktop", N_("The desktop"), NC_("help book", "Using CiukiOS"),
 N_("desktop;icons;wallpaper;taskbar;tray;notification area;Recycle Bin;Start menu;context menu"),
N_("The desktop\n"
"\n"
"The desktop holds icons for Computer, your documents and the\n"
"Recycle Bin, and any shortcuts you add. Double-click an icon to\n"
"open it; right-click for its menu, or right-click the empty\n"
"desktop to arrange icons, refresh or change the display.\n"
"\n"
"The taskbar at the bottom has the Start button, one button for\n"
"each open window, and the notification area (the tray) with the\n"
"volume, network, battery and clock. Rest the pointer on a tray\n"
"icon to see what it shows. Click the speaker for a quick volume\n"
"slider with Mute; double-click the clock to set the date and time.\n"
"\n"
"Deleted files go to the Recycle Bin; open it to restore them or\n"
"to empty it. Choose Start > Settings > Control Panel to change\n"
"the wallpaper, colors, sounds and other settings.\n"
"\n"
"Press F1 with the desktop selected to open this topic.\n")},
{"keys", N_("Keyboard shortcuts"), NC_("help book", "Using CiukiOS"),
 N_("shortcuts;keyboard;hotkeys;accelerator;F1;Alt+Tab;Alt+F4;Ctrl+C;Ctrl+V"),
N_("Keyboard shortcuts\n"
"\n"
"In every window\n"
"  F1               Help for the program.\n"
"  Shift+F1         What's This?: click a control to explain it.\n"
"  Alt or F10       Open the menu bar; arrows move, Enter chooses.\n"
"  Alt+letter       Open that menu or press that button.\n"
"  Tab, Shift+Tab   Move between controls.\n"
"  Esc              Close a menu or a dialog.\n"
"  Ctrl+C/X/V       Copy, cut and paste text.\n"
"\n"
"On the desktop\n"
"  Win or Ctrl+Esc  Open the Start menu.\n"
"  Alt+Tab          Switch between windows.\n"
"  Alt+F4           Close the active window.\n"
"\n"
"Files      Enter open, F2 rename, Del delete, F5 refresh,\n"
"           Backspace up one level.\n"
"CiukNote   Ctrl+N new, Ctrl+O open, Ctrl+S save, Ctrl+F find,\n"
"           F3 find next, Ctrl+H replace, Ctrl+G go to, F5 date.\n"
"Tasks      Del ends the selected task or process.\n"
"Calculator Enter =, Esc C, Del CE, @ square root, r 1/x,\n"
"           F9 +/-, Ctrl+L/R/M/P memory.\n"
"Viewer     PgUp/PgDn previous/next picture, + and - zoom,\n"
"           F best fit, 1 actual size, arrows scroll.\n"
"Clock      Arrows move the day, PgUp/PgDn the month,\n"
"           Home today.\n"
"Volume     Up/Down and PgUp/PgDn volume, Left/Right balance,\n"
"           M mute.\n")},
{"help", N_("Using Help"), NC_("help book", "Using CiukiOS"),
 N_("Help;contents;index;search;F1;What's This;tooltips;Back;topics"),
N_("Using Help\n"
"\n"
"Open Help with F1 in any program (you see the topic about that\n"
"program), from Start > Help, or from a program's Help menu.\n"
"\n"
"Contents   Books hold the topics. Double-click a book, or press\n"
"           Right and Left, to open and close it; click a topic to\n"
"           read it.\n"
"Index      Type the first letters of a word; the list jumps to\n"
"           it. Press Enter or double-click to read the topic.\n"
"Search     Type words and click List Topics. A topic is listed\n"
"           when it contains every word; words match the start of\n"
"           longer words (print finds printing). Put several words\n"
"           in quotation marks to find them together.\n"
"Back       Returns to the topic you read before.\n"
"\n"
"Other help in every program\n"
"  Tooltips     Rest the pointer on a button; a yellow label\n"
"               names it.\n"
"  What's This? Press Shift+F1, or click the ? button in the title\n"
"               bar of a dialog, then click a control to read\n"
"               what it does.\n"
"File > Open shows any text file in this window, read-only.\n")},
{"disk", N_("Files and folders"), NC_("help book", "Using CiukiOS"),
 N_("files;folders;disk;FAT32;long names;Documents;Applications;System;Recycle Bin"),
N_("Files and folders\n"
"\n"
"The system disk is FAT32. Long names are supported. Folders:\n"
"  CiukiOS > System > Applications   built-in programs\n"
"  CiukiOS > System > Settings       machine settings\n"
"  CiukiOS > System > Licenses       licenses\n"
"  CiukiOS > System > Assets         system artwork\n"
"  CiukiOS > Users                   user profiles and documents\n"
"  Programs                         installed programs\n"
"  Games                            your games\n"
"  CiukiOS > Temp                    temporary files\n"
"\n"
"Open a file in Files with Enter or a double click: text files\n"
"open in CiukNote, pictures in the Image Viewer, programs run.\n"
"Deleting a file moves it to the Recycle Bin.\n")},
{"dos", N_("DOS and games"), NC_("help book", "Using CiukiOS"),
 N_("DOS;games;virtual machine;CiukiDOS;Sound Blaster;full screen;dosbox"),
N_("DOS and games\n"
"\n"
"The DOS window (dosbox) starts CiukiDOS in a virtual 8086 machine\n"
"shown in a desktop window, with a virtual VGA, keyboard, mouse,\n"
"Sound Blaster 16 and OPL3 music. Click the window to give it the\n"
"keyboard. Closing the window ends the machine. See the DOS\n"
"Window topic for the details.\n"
"\n"
"Commands inside CiukiDOS: DIR, CD, TYPE, COPY, DEL, REN, MD, RD,\n"
"VER, HELP. DOS games are not distributed with CiukiOS; copy your\n"
"own to the disk. Start > Programs > Games starts the bundled\n"
"shareware games.\n")},
{"sound", N_("Sound and volume"), NC_("help book", "Using CiukiOS"),
 N_("sound;volume;mute;audio;AC'97;speakers;balance"),
N_("Sound and volume\n"
"\n"
"CiukiOS plays sound through Intel AC'97 compatible audio. Volume\n"
"Control sets the master volume (0 to 100), the balance and mute;\n"
"the setting is saved in your user profile and applied again when\n"
"you log on. A muted system stays muted until you clear Mute. DOS\n"
"games use the virtual Sound Blaster; their own volume settings\n"
"never change the master volume.\n"
"\n"
"Control Panel > Sounds and Audio chooses the sound for each\n"
"event, such as the start-up chime, a warning or a new e-mail.\n")},

/* ---- Programs ---- */
{"files", N_("Files"), NC_("help book", "Programs"),
 N_("Files;folders;copy;move;rename;delete;Recycle Bin;properties;view;address bar;icons;details;sort"),
N_("Files\n"
"\n"
"Files shows the disks and folders of the computer. The folder\n"
"tree is on the left and the contents of the open folder on the\n"
"right.\n"
"\n"
"Open        Double-click, or select and press Enter. Text files\n"
"            open in CiukNote; File > Open with CiukNote forces it.\n"
"New         File > New Folder and New Text Document.\n"
"Rename      Select and press F2.\n"
"Delete      Select and press Del; the item goes to the Recycle\n"
"            Bin (Go > Recycle Bin restores or empties it).\n"
"Copy, move  Edit > Cut, Copy and Paste, or drag between folders;\n"
"            the pointer shows the effect.\n"
"Properties  Alt+Enter shows the size, dates and type.\n"
"\n"
"View        Large Icons, List and Details; sort by Name, Size,\n"
"            Type or Modified; F5 refreshes.\n"
"Go          Back (Alt+Left), Forward (Alt+Right), Up One Level\n"
"            (Alt+Up), the Address Bar (Alt+D) and the main\n"
"            places: Computer, Programs, Documents, Desktop,\n"
"            System, Games, Control Panel and the Recycle Bin.\n"
"\n"
"Folders     The tree starts at the Desktop: Computer with its\n"
"            drives, Printers and Control Panel; Network\n"
"            Neighborhood with Entire Network, the computers of\n"
"            your workgroup and their shared folders; the Recycle\n"
"            Bin. Type \\\\NAME in the Address Bar to see a\n"
"            computer's shares.\n"
"Icons       With Auto Arrange off, drag icons where you want\n"
"            them in Large or Small Icons; Line Up Icons tidies\n"
"            them. Each folder remembers its places.\n"
"Customize   View > Customize this Folder sets a background\n"
"            picture, the caption color and the folder's icon.\n"
"File Types  View > Folder Options > File Types: New, Edit,\n"
"            Remove and Set Default for each action; the actions\n"
"            appear in the file's shortcut menu.\n"
"Find        Tools > Find: name, text, dates (between two dates\n"
"            or the previous months or days) and a registered\n"
"            type.\n"
"Options     View > Folder Options: single or double click (also\n"
"            for the desktop icons), hidden files, extensions.\n")},
{"ciuknote", N_("CiukNote"), NC_("help book", "Programs"),
 N_("CiukNote;Notepad;text editor;find;replace;word wrap;font;go to;save;open"),
N_("CiukNote\n"
"\n"
"CiukNote edits plain text files, like Notepad. Files may be up to\n"
"60 KB.\n"
"\n"
"File    New (Ctrl+N), Open (Ctrl+O), Save (Ctrl+S), Save As and\n"
"        Exit. A document with unsaved changes asks before it is\n"
"        replaced or closed.\n"
"Edit    Undo (Ctrl+Z), Cut, Copy, Paste, Delete, Find (Ctrl+F),\n"
"        Find Next (F3), Replace (Ctrl+H), Go To (Ctrl+G), Select\n"
"        All (Ctrl+A) and Time/Date (F5).\n"
"Format  Word Wrap and Font (regular or bold).\n"
"View    Status Bar, with the line and column.\n"
"\n"
"Double-click selects a word. Right-click for a menu of editing\n"
"commands.\n")},
{"wordpad", N_("WordPad"), NC_("help book", "Programs"),
 N_("WordPad;word processor;rich text;RTF;document;write;doc;wri;editor;print;insert;object;picture"),
N_("WordPad\n"
"\n"
"WordPad writes and edits documents with fonts, colors, bullets,\n"
"tabs and pictures. It opens Rich Text Format (.rtf), Word 6, 95\n"
"and 97 (.doc), Write (.wri) and text (.txt) files up to 16 MB and\n"
"saves Rich Text Format or text. A document opened from Word or\n"
"Write is saved under a new .rtf name.\n"
"\n"
"File      New, Open, Save, Save As, Print (Ctrl+P), Print Preview,\n"
"          Page Setup and Exit.\n"
"Edit      Undo and Redo (Ctrl+Z, Ctrl+Y) go back and forward over\n"
"          many changes. Cut, Copy and Paste keep the formatting\n"
"          between WordPad windows and other programs. Find,\n"
"          Find Next (F3) and Replace (Ctrl+H).\n"
"View      Toolbar, Format Bar, Ruler, Status Bar and Options.\n"
"Insert    Date and Time, Picture and Object.\n"
"Format    Font, Bullet Style, Paragraph and Tabs.\n"
"\n"
"Press F1 for this Help and Shift+F1, then click a button, to see\n"
"what it does.\n")
},
{"wordpad-formatting", N_("Formatting text in WordPad"), NC_("help book", "Programs"),
 N_("format;font;bold;italic;underline;color;paragraph;alignment;justify;bullets;indent;WordPad"),
N_("Formatting text in WordPad\n"
"\n"
"Select the text, then choose Format > Font or use the format bar:\n"
"font, size, color, Bold (Ctrl+B), Italic (Ctrl+I) and Underline\n"
"(Ctrl+U). With nothing selected the choice applies to the text\n"
"you type next.\n"
"\n"
"Format > Paragraph sets the left, right and first-line indents and\n"
"the alignment: Left (Ctrl+L), Center (Ctrl+E), Right (Ctrl+R) or\n"
"Justify (Ctrl+J, which spreads the words of every full line to\n"
"both margins). Format > Bullet Style starts a bulleted list;\n"
"press Enter on an empty bullet to end it.\n"
"\n"
"Format > Tabs sets the tab stops of the selected paragraphs.\n")
},
{"wordpad-ruler", N_("WordPad ruler, tabs and units"), NC_("help book", "Programs"),
 N_("ruler;indent;tab stop;units;inches;centimeters;points;picas;word wrap;no wrap;wrap to ruler;options;WordPad"),
N_("WordPad ruler, tabs and units\n"
"\n"
"The ruler shows the margins of the paragraph at the caret. Drag\n"
"the top marker to change the first-line indent, the lower left\n"
"marker to move the left indent and the right marker to change\n"
"the right indent. Click an empty place on the ruler to add a tab\n"
"stop, drag a tab stop to move it, or drag it off the ruler to\n"
"remove it. The change applies to the selected paragraphs.\n"
"\n"
"View > Options chooses the measurement units (inches,\n"
"centimeters, points or picas) for the ruler and the dialogs, and\n"
"the word wrap of each kind of document: to the window, no wrap\n"
"(lines run on, use the scroll bar) or to the ruler (the width of\n"
"the printed page).\n")
},
{"wordpad-pictures", N_("Pictures and objects in WordPad"), NC_("help book", "Programs"),
 N_("picture;image;object;bitmap;BMP;PNG;JPEG;GIF;insert object;embedded;WordPad"),
N_("Pictures and objects in WordPad\n"
"\n"
"Insert > Picture puts a BMP, PNG, JPEG or GIF file at the caret.\n"
"Insert > Object offers a new blank Bitmap Image or a picture\n"
"from a file. A picture is part of the document: it is kept when\n"
"you save as Rich Text Format, copied with the text, and printed.\n"
"A picture wider than the page is reduced to fit.\n"
"\n"
"Pictures and objects in documents from other programs are shown\n"
"when they are PNG, JPEG or bitmaps; other kinds are kept and\n"
"shown as a frame.\n")
},
{"wordpad-files", N_("Word and Write files in WordPad"), NC_("help book", "Programs"),
 N_("Word;doc;wri;Write;import;convert;Windows 3.1;Word 6;Word 97;WordPad"),
N_("Word and Write files in WordPad\n"
"\n"
"WordPad opens Word for Windows 6.0, Word 95 and Word 97 and\n"
"later documents (.doc) and Write documents (.wri) with their\n"
"fonts, sizes, bold, italic, underline, colors, alignment,\n"
"indents, tab stops, bullets and pictures. Tables become\n"
"tab-separated lines. Headers, footers, footnotes and text boxes\n"
"are not shown; WordPad says so when it opens such a file.\n"
"\n"
"Documents with a password, and files from versions of Word\n"
"before 6.0, cannot be opened. Save the document as Rich Text\n"
"Format or text in the program that made it.\n")
},
{"wordpad-printing", N_("Printing from WordPad"), NC_("help book", "Programs"),
 N_("print;printer;preview;page setup;paper;margins;pages;WordPad"),
N_("Printing from WordPad\n"
"\n"
"File > Print Preview shows the pages with the margins of File >\n"
"Page Setup. File > Print (Ctrl+P) or the Print button of the\n"
"preview opens the Print dialog: choose the printer, the pages and\n"
"the number of copies, or print to a file. PostScript and PCL\n"
"printers print the fonts, colors and pictures; a text printer\n"
"prints the characters. The job appears in Printers.\n")
},
{"ciukide", N_("CiukIDE"), NC_("help book", "Programs"),
 N_("CiukIDE;IDE;compiler;build;run;project;C;program;developer"),
N_("CiukIDE\n"
"\n"
"CiukIDE is a small development environment for C programs that\n"
"run on CiukiOS. It builds with the Tiny C Compiler.\n"
"\n"
"Project  New Project creates a Hello window or Hello console\n"
"         program in your Developer folder. Open Project (Ctrl+O)\n"
"         loads one, Save (Ctrl+S) stores the source, Build (F7)\n"
"         compiles it and Run (F5) starts it. Open project.cfg\n"
"         shows the project's settings in Files.\n"
"Edit     Undo, Cut, Copy, Paste and Select All.\n"
"\n"
"Build messages appear below the source. The Developer guide has\n"
"the programming interface and examples.\n")},
{"paint", N_("CiukPaint"), NC_("help book", "Programs"),
 N_("CiukPaint;Paint;drawing;bitmap;pencil;brush;fill;text;select;color;zoom;flip;rotate"),
N_("CiukPaint\n"
"\n"
"CiukPaint draws and edits pictures (BMP and PNG files).\n"
"\n"
"Tool Box  Select, Eraser, Fill, Pick Color, Magnifier, Pencil,\n"
"          Brush, Airbrush, Text, Line, Curve, Rectangle, Polygon,\n"
"          Ellipse and Rounded Rectangle. Rest the pointer on a\n"
"          tool to read what it does; options appear below the\n"
"          tools.\n"
"Colors   Click for the foreground color, right-click for the\n"
"          background color.\n"
"File      New (Ctrl+N), Open (Ctrl+O), Save (Ctrl+S), Save As.\n"
"Edit      Undo (Ctrl+Z), Repeat (Ctrl+Y), Cut, Copy, Paste,\n"
"          Clear Selection and Select All.\n"
"View      Tool Box (Ctrl+T), Color Box (Ctrl+L), Status Bar,\n"
"          Zoom In and Out (Ctrl+PgDn and Ctrl+PgUp), 1x to 8x,\n"
"          Show Grid (Ctrl+G) and Text Font.\n"
"Image     Flip/Rotate (Ctrl+R), Invert Colors (Ctrl+I),\n"
"          Attributes (Ctrl+E) for the size, Clear Image and\n"
"          Draw Opaque.\n")},
{"tasks", N_("Task Manager"), NC_("help book", "Programs"),
 N_("Task Manager;tasks;processes;End Task;End Process;Switch To;performance;CPU;memory;not responding"),
N_("Task Manager\n"
"\n"
"Task Manager lists what is running. Open it from Start >\n"
"Settings, or press Ctrl+Alt+Del.\n"
"\n"
"Applications  The open windows and whether each one is running\n"
"              or not responding. End Task closes the selected\n"
"              window's program, Switch To brings it forward and\n"
"              New Task starts a program by name.\n"
"Processes     Every process with its PID, parent, threads,\n"
"              memory and CPU use. End Process stops the selected\n"
"              one (Del does the same).\n"
"Performance   CPU use and its history, memory, kernel memory and\n"
"              the totals of processes, threads and uptime.\n"
"\n"
"View > Update Speed chooses High, Normal, Low or Paused; Refresh\n"
"Now (F5) updates once. File > Shut Down closes the session.\n")},
{"control", N_("Control Panel"), NC_("help book", "Programs"),
 N_("Control Panel;settings;display;mouse;keyboard;sounds;date;time;system;network;power;game controllers;add remove programs;drivers"),
N_("Control Panel\n"
"\n"
"The Control Panel changes how the computer looks and behaves.\n"
"Open it from Start > Settings; its pages are also listed there.\n"
"\n"
"Display          Background (wallpaper and its position), Appear-\n"
"                 ance (color scheme) and Settings (resolution).\n"
"Mouse, Keyboard  Pointer speed, double-click time, buttons, the\n"
"                 keyboard layout (US or Italian) and repeat.\n"
"Sounds and Audio Volume, and the sound for each event.\n"
"Date and Time    Set the clock, the time zone and the date.\n"
"System           General information, Hardware check, Logs and\n"
"                 the Drivers installed, with their resources.\n"
"Network          The adapters, addresses and connection state.\n"
"Power            Battery and power settings.\n"
"Storage          Disks and removable devices; Safely Remove.\n"
"Add/Remove Programs\n"
"                 Installed programs and games; Remove runs the\n"
"                 program's uninstaller.\n"
"Game controllers Joysticks and their calibration.\n"
"\n"
"Changes apply when you click OK or Apply.\n")},
{"calc", N_("Calculator"), NC_("help book", "Programs"),
 N_("Calculator;calculate;memory;percent;square root;arithmetic"),
N_("Calculator\n"
"\n"
"Calculator does standard arithmetic. Click the buttons or type\n"
"on the keyboard.\n"
"\n"
"  + - * /     Operators; Enter or = gives the result.\n"
"  %           Percentage; @ square root; r reciprocal (1/x).\n"
"  F9          Change sign.\n"
"  Esc         Clear (C); Del clears the entry (CE).\n"
"  Ctrl+L      Clear memory; Ctrl+R recall; Ctrl+M store;\n"
"              Ctrl+P add to memory.\n"
"\n"
"Copy (Ctrl+C) puts the display on the clipboard and Paste\n"
"(Ctrl+V) enters a number from it.\n")},
{"clock", N_("Clock"), NC_("help book", "Programs"),
 N_("Clock;calendar;time;date;analog;digital;month"),
N_("Clock\n"
"\n"
"Clock shows an analog and a digital clock and a month calendar.\n"
"\n"
"  Left, Right     Move the selected day.\n"
"  PgUp, PgDn      Show the previous or next month.\n"
"  Home            Go back to today.\n"
"\n"
"To change the time, date or time zone, use Control Panel > Date\n"
"and Time (also reached by double-clicking the clock in the\n"
"taskbar).\n")},
{"welcome-screen", N_("The Welcome screen"), NC_("help book", "Programs"),
 N_("Welcome;register;registration;tour;Discover CiukiOS;Maintain Your Computer;startup"),
N_("The Welcome screen\n"
"\n"
"Welcome to CiukiOS opens when CiukiOS starts, until you clear \"Show this\n"
"screen each time CiukiOS starts\". Open it again from Programs >\n"
"Accessories > System Tools > Welcome to CiukiOS.\n"
"\n"
"  Register Now      Records your name and organization; System\n"
"                    Properties shows them. Nothing is sent.\n"
"  Connect to the Internet   Opens Internet Properties.\n"
"  Discover CiukiOS  A short tour of CiukiOS.\n"
"  Maintain Your Computer    Opens the Maintenance Wizard.\n")},
{"update", N_("CiukiOS Update"), NC_("help book", "Programs"),
 N_("CiukiOS Update;update;updates;package;restore previous version;rollback"),
N_("CiukiOS Update\n"
"\n"
"CiukiOS Update installs signed CiukiOS update packages (.cup).\n"
"Open it from the top of the Start menu or from Settings.\n"
"\n"
"It lists the packages in the Updates folder of Documents; Check\n"
"Removable Disks also looks at floppies, CDs and other drives, and\n"
"Browse opens any package. \"Ready to install\" marks the package\n"
"built for this computer. Install checks the signature and every\n"
"file. Closed applications and their files can be updated now\n"
"without restarting. The window shows Verify, Copy and Finalize\n"
"progress and keeps the previous version for recovery.\n"
"\n"
"If files are in use, close the named programs and click Retry.\n"
"Core system updates need a restart. Choose Restart now or Later;\n"
"Later keeps the update pending and leaves a tray notification.\n"
"The next normal restart installs it. Updates sent over SSH also\n"
"open this window, or show it when you next log on.\n"
"\n"
"Restore Previous Version returns to the version before the last\n"
"update. Only administrators can install or restore updates.\n")},
{"quickview", N_("Quick View"), NC_("help book", "Programs"),
 N_("Quick View;preview;view a file;text;pictures;programs;Open File for Editing"),
N_("Quick View\n"
"\n"
"Quick View shows a file without opening its program. Right-click\n"
"a text file, a picture or a program in Files or on the desktop\n"
"and choose Quick View. You can also drop another file onto the\n"
"Quick View window.\n"
"\n"
"  File > Open File for Editing   Opens the file in its program.\n"
"  View > Increase Font (+)       Larger text.\n"
"  View > Decrease Font (-)       Smaller text.\n"
"  View > Page View               Wraps the text on a page.\n"
"  Arrow keys, PgUp, PgDn         Scroll the text.\n"
"\n"
"Programs are shown as a summary of their header. Very large text\n"
"files are shown in part, with a notice in the status bar.\n")},
{"serial", N_("Serial Terminal"), NC_("help book", "Programs"),
 N_("serial;COM;modem;dial;answer;phone;TAPI;dialing properties;transfer;XMODEM;YMODEM;ZMODEM;Kermit"),
N_("Serial Terminal\n\n"
"Use Call > Properties to choose a COM port, speed and framing.\n"
"Connect opens a direct serial session. Call > Dial places a modem\n"
"call through TAPI with the first modem of Control Panel > Modems:\n"
"its own initialization, dial and answer commands are used, and a\n"
"number written as +country (area) number follows the Dialing\n"
"Properties of Control Panel > Telephony (outside line, area code\n"
"and long-distance rules). Answer Call waits for the modem to ring\n"
"and answers. Disconnect hangs up, or cancels a call being set up.\n\n"
"Phone numbers accept digits, spaces, parentheses, +, *, #, comma\n"
"for a pause and W to wait for a dial tone. Busy, no dial tone, no\n"
"answer and other results appear in the status bar.\n\n"
"File > Save As keeps the connection in a .cserial file. Open\n"
"or double-click that file to reconnect; a saved phone number\n"
"dials the modem. File > New restores a direct COM connection.\n"
"Use Transfer for text/capture or XMODEM. YMODEM, ZMODEM and\n"
"Kermit can send several selected files or receive into a folder.\n"
"Existing receive files are kept. View also has flow control and\n"
"Automatic ZMODEM Receive, with a saved destination folder.\n"
"HyperTerminal .ht session files use an undocumented format and\n"
"are not opened; create the connection again and save it.\n")},

{"briefcase", N_("Briefcase"), NC_("help book", "Programs"),
 N_("Briefcase;synchronize;portable;conflict;original;split"),
N_("Briefcase\n\n"
"Use File > New Briefcase to select or create a folder, then Add\n"
"File to keep a portable copy of an original file. Open Briefcase\n"
"opens an existing folder of relationships. Dragging files into\n"
"the window also adds them.\n\n"
"Refresh checks the contents of both files. Update Selection or\n"
"Update All copies the changed version over its unchanged partner.\n"
"If both files changed, select the file and choose which version\n"
"to keep. Update All leaves conflicts for you to resolve.\n\n"
"An unavailable original never deletes the portable copy. A missing\n"
"portable copy can be restored from the original. Split from\n"
"Original keeps both files and stops tracking their relationship.\n"
"Find Original shows the original file's location.\n\n"
"Add Folder tracks a directory tree, including empty folders.\n"
"Up to 256 file or folder relationships are tracked. Conflicting\n"
"trees require choosing a whole version. Document-specific merging\n"
"and the Windows Briefcase database format are not supported.\n")},

{"viewer", N_("Image Viewer"), NC_("help book", "Programs"),
 N_("Image Viewer;pictures;PNG;JPEG;BMP;GIF;TIFF;annotations;thumbnails;zoom;best fit"),
N_("Image Viewer\n"
"\n"
"Image Viewer shows PNG, JPEG, BMP, GIF and TIFF pictures. Open a\n"
"picture from File > Open or from Files; the other pictures in\n"
"the same folder follow.\n"
"\n"
"  PgUp, PgDn      Previous and next picture.\n"
"  + and -         Zoom in and out.\n"
"  F               Fit the picture to the window.\n"
"  1               Actual size.\n"
"  Arrow keys      Scroll a picture larger than the window.\n"
"  Ctrl+PgUp/PgDn  Previous and next TIFF page.\n"
"\n"
"View > Page Thumbnails shows the document pages. Annotation\n"
"offers Line, Rectangle, Highlight, Text, Color and Undo. Draw\n"
"on the picture after selecting a tool. Save As exports the\n"
"current page; Save All Pages as TIFF exports the document.\n"
"Annotations are flattened into saved pictures. Scanner\n"
"acquisition is not available.\n")},
{"recorder", N_("Sound Recorder"), NC_("help book", "Programs"),
 N_("Sound Recorder;record;WAV;paste;mix;microphone"),
 N_("Sound Recorder\n\nRecord captures the selected input; Stop ends capture or playback.\nCopy Object copies the sound, including WAV data. Paste Insert shifts\nthe sound after the current position. Paste Mix combines sounds,\nlimits peaks and extends the recording when necessary. The editor\nholds at most 60 seconds. A failed paste keeps your recording.\n\nAudio Properties opens the system Multimedia settings. File Properties\nshows the sound format. Choose Sound format and Convert Now to change\nthe sound, or Recording formats to select the next recording format.\nCancel keeps the sound. Lossy formats reduce quality. Save writes the\nchanges to disk. The main format lists select the next save format.\n")},
{"mixer", N_("Volume Control"), NC_("help book", "Programs"),
 N_("Volume Control;volume;balance;mute;speakers"),
N_("Volume Control\n"
"\n"
"Volume Control sets the master volume, the left-right balance\n"
"and mute. The speaker in the notification area offers a quick\n"
"volume slider with Mute.\n"
"\n"
"  Up, Down, PgUp, PgDn   Volume.\n"
"  Left, Right            Balance.\n"
"  M                      Mute or unmute.\n"
"\n"
"Options > Properties chooses Playback, Recording or Other and the\n"
"controls shown. Options > Advanced Controls shows Advanced buttons\n"
"under controls with device tone or microphone boost settings.\n"
"Unsupported device controls cannot be changed.\n"
"\n"
"The settings are kept after a restart. See Sound and volume.\n")},
{"charmap", N_("Character Map"), NC_("help book", "Programs"),
 N_("Character Map;characters;symbols;copy;font"),
N_("Character Map\n"
"\n"
"Character Map shows the characters of the system font. Click a\n"
"character to select it; click it again, or choose Select, to add\n"
"it to the Characters to copy box. Copy puts that text on the\n"
"clipboard to paste into another program.\n")},
{"music", N_("Music Player"), NC_("help book", "Programs"),
 N_("Music Player;music;WAV;MP3;Ogg;playlist;play;pause;stop"),
N_("Music Player\n"
"\n"
"Music Player plays WAV, MP3 and Ogg Vorbis files and M3U\n"
"playlists.\n"
"\n"
"File      Open a file, playlist or folder; Add Files or Add\n"
"          Folder to the playlist; Save Playlist (Ctrl+S); Clear\n"
"          Playlist.\n"
"Playback  Play, Pause, Stop, Previous (PgUp) and Next (PgDn).\n"
"\n"
"Double-click an entry of the playlist to play it. Playback\n"
"continues through the list. The master volume is set in Volume\n"
"Control.\n")},
{"regedit", N_("Registry Editor"), NC_("help book", "Programs"),
 N_("Registry Editor;registry;key;value;string;integer;boolean;binary;import;export;find"),
N_("Registry Editor\n"
"\n"
"Registry Editor shows and changes the registry, the settings\n"
"store of the system and its programs. Wrong changes can stop\n"
"programs from working: export a branch before editing it.\n"
"\n"
"The tree on the left lists the roots: System, Desktop, Programs,\n"
"Users and Hardware. The values of the selected key are on the\n"
"right.\n"
"\n"
"File  Import merges a registry file, Export branch saves the\n"
"      selected key and its subkeys, Refresh (F5) rereads.\n"
"Edit  New key, string, integer, boolean or binary value; Edit\n"
"      value; Delete; Find (Ctrl+F) and Find next (F3).\n")},
{"hwreport", N_("Hardware Report"), NC_("help book", "Programs"),
 N_("Hardware Report;hardware;report;devices;drivers;PCI;save;rescue"),
N_("Hardware Report\n"
"\n"
"Hardware Report collects what CiukiOS found in the computer: the\n"
"processor, memory, disks, display, network, audio and USB\n"
"devices, and which driver owns each. Use it to describe a\n"
"problem or to check that a machine is supported.\n"
"\n"
"Save writes the report as a text file; the file can be read in\n"
"CiukNote or in this Help window.\n")},
{"terminal", N_("Terminal"), NC_("help book", "Programs"),
 N_("Terminal;command prompt;commands;DIR;CD;COPY;DEL;TYPE;Lua;shell;batch"),
N_("Terminal\n"
"\n"
"Terminal is a command prompt in a window.\n"
"\n"
"DIR/ls [path]          CD/cd [path|Computer]\n"
"COPY/cp src dst        MOVE/mv src dst     REN src dst\n"
"DEL/rm files           MD/mkdir dir        RD/rmdir dir\n"
"TYPE/cat files         CLS/clear           ECHO text\n"
"VER  HELP  EXIT        START program [file]\n"
"NET                    AUDIO [volume 0..100|mute|unmute]\n"
"TASKS [KILL pid]       DISPLAY             MEM\n"
"DATE  TIME             SHUTDOWN            REBOOT\n"
"LUA [script.lua args]  script.lua [args]\n"
"\n"
"Quote paths with spaces; * and ? match names. Tab completes a\n"
"path, Up and Down recall the history, PgUp and PgDn scroll.\n"
"Ctrl+C copies the selection or interrupts a command; Ctrl+V\n"
"pastes. Right-click for Copy, Clear and Help.\n")},
{"mail", N_("Mail and News"), NC_("help book", "Programs"),
 N_("mail;e-mail;news;newsgroups;POP3;IMAP;SMTP;NNTP;SSL;TLS;secure connection;HTML;rich text;groups;address book;contacts;vCard;LDAP;attachments"),
N_("Mail and News\n"
"\n"
"Start > Programs > Mail and News reads and sends e-mail and\n"
"newsgroup articles. Tools > Accounts adds a mail account (a POP3\n"
"or IMAP server for incoming mail, an SMTP server for outgoing\n"
"mail) or a news account (NNTP server). Passwords are asked once\n"
"per session and are never saved.\n"
"\n"
"Secure connection (SSL), on each server of an account, encrypts\n"
"the connection. On the usual ports (110, 143, 25, 587 and 119) the\n"
"connection is secured with STARTTLS; on 995, 993, 465 and 563 it\n"
"is encrypted from the start. A server that cannot encrypt is never\n"
"used in clear. Certificates are checked with the trusted roots of\n"
"Internet Properties, and the computer's date must be correct.\n"
"Without SSL, authentication uses CRAM-MD5 (or APOP with POP3)\n"
"when the server offers it, so the password is not sent. Log on\n"
"using Secure Password Authentication allows only these methods,\n"
"with or without SSL: a server that does not offer them is not used.\n"
"\n"
"Send and Receive sends the Outbox and downloads new mail into the\n"
"Inbox. With Leave a copy on server, POP3 messages stay on the\n"
"server and are not downloaded twice. A message whose sending could\n"
"not be confirmed stays in the Outbox marked uncertain and is not\n"
"sent again until you decide. Tools > Options checks for new\n"
"messages every 30 minutes, or at the interval you choose; every\n"
"IMAP account whose server supports it reports new mail at once\n"
"(IDLE).\n"
"\n"
"With an IMAP account the mail stays on the server: the account\n"
"lists the server's folders, and Send and Receive keeps read,\n"
"replied and deleted messages in step and copies the messages you\n"
"send to the server's Sent folder (Sent Items is created when the\n"
"server has none). File > New Folder, Rename Folder and Delete\n"
"Folder change the folders on the server; the Inbox cannot be\n"
"renamed or deleted.\n"
"\n"
"New Message opens the compose view: To, Cc, Bcc, Subject, the text\n"
"and Attach for files. Message > Rich Text (HTML) sends the text as\n"
"HTML together with a plain copy for programs that do not show\n"
"HTML; Plain Text sends text only, and news articles are always\n"
"plain text. Check Names completes names, nicknames and group names\n"
"from the Address Book. Reply, Reply All, Forward and Save\n"
"Attachments work on the selected message; Save Draft keeps\n"
"unfinished messages in Drafts.\n"
"\n"
"File > Open Attachment opens an attachment of the selected message\n"
"with the program registered for its type. Programs, scripts and\n"
"shortcuts (.exe, .bat, .vbs, .lnk and similar) and files without an\n"
"extension are never opened from mail; keep them with Save\n"
"Attachments. Messages in the ISO-8859, Windows, KOI8, Japanese,\n"
"Chinese and Korean character sets and in Unicode are shown in\n"
"their own letters.\n"
"\n"
"HTML messages are shown as web pages, without scripts. Pictures\n"
"from the Internet are blocked so the sender cannot tell that you\n"
"read the message; the bar above the message downloads them.\n"
"Pictures sent with the message are shown, also when the page names\n"
"them by address. Links open in the browser, and e-mail links start\n"
"a new message. Edit > Copy copies the selected text.\n"
"\n"
"File > Print prints the selected message: an HTML message through\n"
"the browser's Print dialog, a text message with its From, Sent,\n"
"To, Cc and Subject lines through the same Print dialog and page\n"
"settings as CiukNote.\n"
"\n"
"For newsgroups, select the news account and Reset List, subscribe\n"
"to groups, then open a group to download its headers. Bodies are\n"
"fetched when you open an article; New Post writes to the group.\n"
"\n"
"The Address Book (also Find People) keeps contacts and groups: New\n"
"Group collects contacts and addresses under one name, and typing\n"
"that name in To, Cc or Bcc sends to every member. It imports\n"
"Windows Address Book .wab files, vCard, LDIF and CSV, exports CSV,\n"
"vCard and LDIF, and searches LDAP directory services added with\n"
"Tools > Add Directory Service. Windows programs reach the same\n"
"contacts through the Windows Address Book (wab32.dll).\n")},

{"telnet", N_("Telnet"), NC_("help book", "Programs"),
 N_("telnet;remote;host;VT100;VT52;ANSI;terminal;logging"),
N_("Telnet\n\n"
"Start > Programs > Accessories > Communications > Telnet connects to\n"
"a remote computer. Connect > Remote System asks for the Host Name,\n"
"the Port (telnet or a number) and the terminal type (vt100, ansi or\n"
"vt52); the four most recent hosts are listed on the Connect menu.\n"
"You can also type telnet host in Run or in the Terminal.\n\n"
"Terminal > Preferences sets Local Echo, Blinking or Block Cursor,\n"
"VT100 Arrows (cursor keys as typed instead of application mode),\n"
"the emulation and the scroll-back Buffer Size. PgUp and PgDn or the\n"
"mouse wheel scroll back. Terminal > Start Logging writes the session\n"
"text to a file; Stop Logging closes it.\n\n"
"Edit > Copy copies the visible screen and Edit > Paste types the\n"
"clipboard text. Connect > Disconnect ends the session.\n")},

{"gfxdemo", N_("Graphics Demo"), NC_("help book", "Programs"),
 N_("Graphics Demo;graphics;benchmark;acceleration;display;test"),
N_("Graphics Demo\n"
"\n"
"Graphics Demo draws animated scenes and measures the display:\n"
"a screen-size fill, a 256 x 256 copy and a screen-size 8 x 8\n"
"pattern. It shows whether the display driver accelerates\n"
"drawing. Close the window to stop it.\n")},
{"dosbox", N_("DOS Window"), NC_("help book", "Programs"),
 N_("DOS Window;dosbox;DOS;CiukiDOS;virtual machine;games;keyboard;mouse;full screen"),
N_("DOS Window\n"
"\n"
"The DOS window runs one CiukiDOS virtual machine. Click inside\n"
"it to give it the keyboard and mouse; press Alt+Tab or click\n"
"another window to leave. F1 and the other keys go to the DOS\n"
"program, not to Help, while the window has the focus.\n"
"\n"
"Closing the window ends the machine; the window asks first when\n"
"a program is running. Programs > Games opens the window and\n"
"starts a bundled game; to start your own, type its name at the\n"
"DOS prompt.\n"
"\n"
"A game starts full screen when it switches to a graphics mode;\n"
"its text screens and the DOS prompt stay in the window. Alt+Enter\n"
"switches between full screen and the window, and the window\n"
"remembers the choice for that program. Properties > Screen in the\n"
"window's toolbar, or in the program file's Properties, sets it.\n"
"If the display cannot show the game full screen, it keeps\n"
"running in the window.\n")},
{"lua", N_("Lua"), NC_("help book", "Programs"),
 N_("Lua;script;scripting;interpreter;.lua"),
N_("Lua\n"
"\n"
"The Lua 5.4 interpreter runs scripts. Start it from Terminal:\n"
"\n"
"  LUA script.lua args    runs a script\n"
"  LUA                    interactive mode; .exit leaves it\n"
"\n"
"A file ending in .lua can also be run by its name.\n")},
{"netsurf", N_("NetSurf"), NC_("help book", "Programs"),
 N_("NetSurf;browser;web;internet;address;links;pages;download"),
N_("NetSurf\n"
"\n"
"NetSurf is the web browser. Type an address in the address bar\n"
"and press Enter; click a link to follow it. The Back and Forward\n"
"buttons move through the pages you have seen. The network\n"
"adapter must be connected: see Control Panel > Network.\n")},
{"demo", N_("Ciuki Demo"), NC_("help book", "Programs"),
 N_("Ciuki Demo;demo;portrait;graphics"),
N_("Ciuki Demo\n"
"\n"
"Ciuki Demo is a small window that shows the Ciuki portrait. It\n"
"also checks that the desktop and the graphics path work.\n")},

/* ---- Troubleshooting ---- */
{"troubleshooting", N_("Troubleshooting"), NC_("help book", "Troubleshooting"),
 N_("troubleshooting;problems;trouble;repair;Safe mode"),
N_("Troubleshooting\n"
"\n"
"Choose the problem that matches yours:\n"
"  A program is not responding\n"
"  There is no sound\n"
"  The screen looks wrong\n"
"  A DOS game will not start\n"
"  The network does not work\n"
"  Files or the disk give errors\n"
"\n"
"Safe mode: choose it in the boot menu to start without drivers\n"
"that failed before.\n")},
{"hung", N_("A program is not responding"), NC_("help book", "Troubleshooting"),
 N_("not responding;hung;frozen;End Task;Task Manager;pointer;keyboard"),
N_("A program is not responding\n"
"\n"
"1. Wait a few seconds: a program busy with a long job may\n"
"   answer in a moment.\n"
"2. Open Task Manager (Ctrl+Alt+Del, or Start > Settings), choose\n"
"   the program on the Applications tab and click End Task.\n"
"   Unsaved work in that program is lost.\n"
"3. If the pointer or the keyboard stops, press and release Alt,\n"
"   then click the desktop; the desktop repairs held keys and\n"
"   buttons.\n"
"4. If the whole desktop does not answer, restart the computer\n"
"   and, if it happens again, start in Safe mode.\n")},
{"nosound", N_("There is no sound"), NC_("help book", "Troubleshooting"),
 N_("no sound;silent;mute;volume;speakers;audio;AC'97"),
N_("There is no sound\n"
"\n"
"1. Check that the speakers are on, plugged in and turned up.\n"
"2. Open Volume Control and make sure Mute is clear and the\n"
"   volume is above zero.\n"
"3. Open Control Panel > Sounds and Audio and play a sound from\n"
"   the list; the Hardware Report shows whether an audio device\n"
"   was found.\n"
"4. DOS games use their own sound settings: choose Sound Blaster\n"
"   16 in the game's setup.\n")},
{"display-trouble", N_("The screen looks wrong"), NC_("help book", "Troubleshooting"),
 N_("display;screen;resolution;colors;flicker;black screen;monitor"),
N_("The screen looks wrong\n"
"\n"
"1. Open Control Panel > Display > Settings and choose a\n"
"   resolution that the monitor supports; CiukiOS asks you to\n"
"   confirm within 15 seconds or goes back to the old mode.\n"
"2. If the picture is unreadable, restart and choose Safe mode\n"
"   in the boot menu, then choose the resolution again.\n"
"3. Wrong colors or a garbled wallpaper: choose another one on\n"
"   the Background page.\n")},
{"dosgame-trouble", N_("A DOS game will not start"), NC_("help book", "Troubleshooting"),
 N_("DOS game;game;will not start;memory;sound;crash;dosbox"),
N_("A DOS game will not start\n"
"\n"
"1. Check the file name at the DOS prompt: DIR shows the files\n"
"   of the folder, then type the program's name.\n"
"2. Set the game's sound to Sound Blaster 16 (port 220, IRQ 5,\n"
"   DMA 1) and its music to OPL3 / Adlib.\n"
"3. Close other windows first: the DOS window needs memory.\n"
"4. Games are not included with CiukiOS except the shareware\n"
"   games in Programs > Games.\n")},
{"network-trouble", N_("The network does not work"), NC_("help book", "Troubleshooting"),
 N_("network;Internet;adapter;address;DHCP;cable;browser"),
N_("The network does not work\n"
"\n"
"1. Check that the network cable is plugged in at both ends.\n"
"2. Open Control Panel > Network: the adapter must be listed\n"
"   and connected, with an address. The NET command in Terminal\n"
"   shows the same.\n"
"3. If no adapter is listed, the Hardware Report shows whether\n"
"   the network device was found and which driver owns it.\n")},
{"disk-trouble", N_("Files or the disk give errors"), NC_("help book", "Troubleshooting"),
 N_("disk;errors;file;cannot be read;scandisk;FAT32;full"),
N_("Files or the disk give errors\n"
"\n"
"1. A file that cannot be read may be on a removable disk that\n"
"   has been taken out: put it back, or copy the file first.\n"
"2. Remove USB sticks and cards with Safely Remove (Files or\n"
"   Control Panel > Storage) so that nothing is lost.\n"
"3. A full disk refuses new files: empty the Recycle Bin and\n"
"   delete files you no longer need.\n"
"4. Always shut down with Start > Shut Down, so that everything\n"
"   is written to the disk first.\n")},

/* ---- Reference ---- */
{"startup-trouble", N_("Startup and shutdown problems"), NC_("help book", "Troubleshooting"),
 N_("startup;shutdown;boot;restart;recovery"),
N_("Startup and shutdown problems\n\n"
"Select the troubleshooter below. It asks when the problem began and helps\n"
"you compare a failed startup with a working configuration. Record the last\n"
"boot message and save your work before restarting or changing a driver.\n")},
{"memory-trouble", N_("Not enough memory"), NC_("help book", "Troubleshooting"),
 N_("memory;resources;allocation;programs"),
N_("Not enough memory\n\n"
"Select the troubleshooter below. Check whether closing unused programs\n"
"allows the operation to finish. Save work before closing a program. Compare\n"
"the program's requirements with Hardware Report and record the exact error.\n")},
{"print-trouble", N_("Printing problems"), NC_("help book", "Troubleshooting"),
 N_("printing;printer;paper;port;test page"),
N_("Printing problems\n\n"
"Select the troubleshooter below. First distinguish a printer fault from\n"
"a connection or program problem by printing the printer's own test page.\n"
"Then check its port and try a short document in another program.\n")},
{"hardware-trouble", N_("Hardware conflicts"), NC_("help book", "Troubleshooting"),
 N_("hardware;conflicts;resources;devices;driver"),
N_("Hardware conflicts\n\n"
"Select the troubleshooter below. Compare Hardware Report with the device\n"
"documentation and the last working configuration. Record device and driver\n"
"changes. Turn the power off before moving internal hardware.\n")},
{"reportproblem", N_("Reporting a problem"), NC_("help book", "Troubleshooting"),
 N_("report;problem;logs;collect;beta;tester;crash;hang;privacy;CIUKILOG.ZIP"),
N_("Reporting a problem\n\n"
"Collect logs for CiukiOS saves, in one file named CIUKILOG.ZIP, what the\n"
"CiukiOS team needs to study a problem: the hardware report, the logs of\n"
"this boot, the previous one and the last one that failed, the black box,\n"
"crash, hang and startup records, the last self-test report, the driver\n"
"states and the installed build.\n\n"
"Open it from Start > Programs > Accessories > System Tools, from Hardware\n"
"Report, from the Help menu of this window or from the Collect logs button\n"
"of a program error or of a failed shut down. Choose where to save the file\n"
"(a USB stick, a floppy disk, another disk or Documents) and click Save.\n\n"
"Before saving, user, computer and network names, user folders and file\n"
"names, IP and MAC addresses, e-mail, IRC and Telegram names and typed text\n"
"are removed. Only this open collection window, with Send to ciukios.com\n"
"when connected checked, sends the scrubbed ZIP and your optional description\n"
"over verified HTTPS after saving. The file is kept, and a report code or\n"
"failure reason is shown. Nothing is sent at boot or queued for later.\n"
"If offline or the upload fails, open %s; the report page\n"
"is linked there. Upload the ZIP by hand through the form, with a\n"
"description of the problem. You can use another computer with Internet\n"
"access.\n\n"
"When CiukiOS does not start: start it in Safe mode and collect the logs\n"
"there, or start the computer from the Setup CD and use Rescue > Collect\n"
"logs, which reads the installed disk and saves on a USB stick. For a\n"
"computer that stops early, choose \"Start with diagnostic logging\" in the\n"
"Startup menu (hold Ctrl or press F8 at startup) once, then collect.\n")},
{"graphics-trouble", N_("Windows game graphics problems"), NC_("help book", "Troubleshooting"),
 N_("graphics;Windows games;DirectX;OpenGL;display"),
N_("Windows game graphics problems\n\n"
"Select the troubleshooter below. Determine whether the problem affects one\n"
"game or several. Check the game's required graphics API and the supported\n"
"adapter and display mode. Record the exact error before changing settings.\n")},
{"about", N_("About CiukiOS"), NC_("help book", "Reference"),
 N_("About;version;copyright;Ciuki;license"),
N_("About CiukiOS\n"
"\n"
"CiukiOS - Classic computing, one woof at a time.\n"
"\n"
"The About CiukiOS window shows the version, a summary of this\n"
"computer, the credits and the licenses. Choose Help > About\n"
"CiukiOS in this window or Start > About CiukiOS to open it.\n"
"System Information in that window gives the full hardware report.\n")},
{"credits", N_("Credits and licenses"), NC_("help book", "Reference"),
 N_("credits;licenses;licenses;Tango;stb_image;Lua;newlib;copyright"),
N_("Credits and licenses\n"
"\n"
"Tango Icon Theme 0.8.90         Public Domain (assets/icons)\n"
"stb_image v2.30, Sean Barrett   MIT or Public Domain\n"
"                                (System > Licenses > stb_image.txt)\n"
"Lua 5.4.8                       MIT (System > Licenses)\n"
"newlib                          BSD-style (System > Licenses)\n"
"CiukiDOS                        FreeDOS components, GPL\n"
"\n"
"The Ciuki portrait and photograph are project assets of\n"
"CiukiOS; the code licenses do not cover them.\n"
"\n"
"The Credits and Licenses pages of About CiukiOS list every\n"
"component with its version and license.\n")},
};
const unsigned help_topic_count = sizeof(help_topics) / sizeof(help_topics[0]);

/* ---- the topic model ---- */
static int lower(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
static int alnum(int c) { return c >= 0x80 /* UTF-8 letters */ || (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
static int prefix_nocase(const char *s, const char *p, size_t n)
{
    for (size_t i = 0; i < n; i++) if (!s[i] || lower((unsigned char)s[i]) != lower((unsigned char)p[i])) return 0;
    return 1;
}
static int compare_nocase(const char *a, const char *b)
{
    for (;; a++, b++) {
        int x = lower((unsigned char)*a), y = lower((unsigned char)*b);
        if (x != y) return x < y ? -1 : 1;
        if (!x) return 0;
    }
}

/* The table keeps the English msgids (they are also what the host tests and the
 * id lookups see); every displayed or searched string goes through these. */
const char *help_title(unsigned topic) { return topic < help_topic_count ? _(help_topics[topic].title) : ""; }
const char *help_keywords(unsigned topic) { return topic < help_topic_count ? _(help_topics[topic].keywords) : ""; }
const char *help_text(unsigned topic)
{
    if (topic >= help_topic_count) return "";
    const char *text = _(help_topics[topic].text);
    if (!strcmp(help_topics[topic].id,"reportproblem")) {
        static char report[4096];
        snprintf(report,sizeof(report),text,CIUKI_REPORT_URL);
        return report;
    }
    return text;
}

int help_topic_find(const char *id)
{
    if (!id) return -1;
    for (unsigned i = 0; i < help_topic_count; i++) if (!strcmp(help_topics[i].id, id)) return (int)i;
    return -1;
}
int help_topic_argument(const char *argument)
{
    if (!argument || strncmp(argument, "topic:", 6)) return -1;
    return help_topic_find(argument + 6);
}

unsigned help_book_count(void)
{
    unsigned n = 0;
    for (unsigned i = 0; i < help_topic_count; i++) {
        const char *book = help_topics[i].book; unsigned seen = 0;
        if (!book) continue;
        for (unsigned j = 0; j < i; j++) if (help_topics[j].book && !strcmp(help_topics[j].book, book)) { seen = 1; break; }
        n += !seen;
    }
    return n;
}
static const char *raw_book(unsigned book)
{
    unsigned n = 0;
    for (unsigned i = 0; i < help_topic_count; i++) {
        const char *name = help_topics[i].book; unsigned seen = 0;
        if (!name) continue;
        for (unsigned j = 0; j < i; j++) if (help_topics[j].book && !strcmp(help_topics[j].book, name)) { seen = 1; break; }
        if (!seen && n++ == book) return name;
    }
    return NULL;
}
const char *help_book(unsigned book)
{
    const char *name = raw_book(book);
    return name ? C_("help book", name) : NULL;
}
int help_topic_book(unsigned topic)
{
    if (topic >= help_topic_count || !help_topics[topic].book) return -1;
    for (unsigned b = 0; b < help_book_count(); b++) if (!strcmp(raw_book(b), help_topics[topic].book)) return (int)b;
    return -1;
}

static int index_order(const void *a, const void *b)
{
    const struct help_index_entry *x = a, *y = b;
    int c = compare_nocase(x->keyword, y->keyword);
    return c ? c : x->topic < y->topic ? -1 : x->topic > y->topic;
}
unsigned help_index_build(struct help_index_entry *out, unsigned capacity)
{
    unsigned n = 0;
    for (unsigned t = 0; t < help_topic_count; t++) {
        const char *p = help_keywords(t);
        while (p && *p) {
            const char *end = strchr(p, ';');
            size_t len = end ? (size_t)(end - p) : strlen(p);
            while (len && *p == ' ') { p++; len--; }
            while (len && p[len - 1] == ' ') len--;
            if (len && len < HELP_KEYWORD_MAX && n < capacity) {
                memcpy(out[n].keyword, p, len); out[n].keyword[len] = 0; out[n].topic = t; n++;
            }
            p = end ? end + 1 : p + strlen(p);
        }
    }
    qsort(out, n, sizeof(*out), index_order);
    return n;
}
unsigned help_index_seek(const struct help_index_entry *e, unsigned count, const char *prefix)
{
    size_t n = strlen(prefix);
    while (n && prefix[n - 1] == ' ') n--;
    if (!n) return 0 < count ? 0 : count;
    for (unsigned i = 0; i < count; i++) if (prefix_nocase(e[i].keyword, prefix, n)) return i;
    return count;
}

/* Occurrences of the word or phrase w (length wl) starting at a word boundary of hay. */
static unsigned count_word(const char *hay, const char *w, size_t wl)
{
    unsigned n = 0;
    for (size_t i = 0; hay[i]; i++) {
        if (i && alnum((unsigned char)hay[i - 1]) && alnum((unsigned char)w[0])) continue;
        if (prefix_nocase(hay + i, w, wl)) n++;
    }
    return n;
}
unsigned help_search(const char *query, struct help_hit *hits, unsigned capacity)
{
    char words[8][64]; size_t lengths[8]; unsigned count = 0;
    const char *p = query ? query : "";
    while (*p && count < 8) {
        while (*p == ' ' || *p == '\t') p++;
        if (!*p) break;
        const char *start = p; int quoted = *p == '"';
        if (quoted) { start = ++p; while (*p && *p != '"') p++; }
        else while (*p && *p != ' ' && *p != '\t') p++;
        size_t len = (size_t)(p - start);
        if (quoted && *p == '"') p++;
        if (!len) continue;
        if (len > 63) len = 63;
        memcpy(words[count], start, len); words[count][len] = 0; lengths[count++] = len;
    }
    if (!count || !capacity) return 0;
    unsigned found = 0;
    for (unsigned t = 0; t < help_topic_count; t++) {
        unsigned score = 0; int all = 1;
        for (unsigned w = 0; w < count && all; w++) {
            unsigned title = count_word(help_title(t), words[w], lengths[w]);
            unsigned keywords = count_word(help_keywords(t), words[w], lengths[w]);
            unsigned text = count_word(help_text(t), words[w], lengths[w]);
            if (!title && !keywords && !text) all = 0;
            score += title * 8 + keywords * 6 + (text < 10 ? text : 10);
        }
        if (!all) continue;
        /* Insertion by score (stable: topic order breaks ties). */
        unsigned at = found;
        while (at && hits[at - 1].score < score) at--;
        if (at >= capacity) continue;
        if (found < capacity) found++;
        for (unsigned k = found - 1; k > at; k--) hits[k] = hits[k - 1];
        hits[at] = (struct help_hit){t, score};
    }
    return found;
}
