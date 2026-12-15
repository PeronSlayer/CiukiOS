# Terminal

Open **Programs → Terminal** for CiukiOS's native command prompt. The Terminal
is a resizable monospace grid, initially 80×25, with 1000 retained output lines.
Its working directory starts in the active user's My Documents folder.
Commands are case insensitive. Terminal and the SSH command prompt share
the native interpreter. Type `HELP` for the command list or `command /?`
for its syntax and supported switches.

| Command | Use |
| --- | --- |
| `DIR [path]`, `ls [path]` | List files, directories, or mounted drives in Computer. |
| `CD [path]`, `cd [path]` | Show or change the working directory. `..` goes up. |
| `C:`, `D:` | Go to that drive's root; additional drives must be mounted. |
| `COPY source destination`, `cp` | Copy a file or directory. Wildcard sources need a destination folder. |
| `MOVE source destination`, `mv` | Move a file or directory, including between mounted drives. |
| `REN source destination` | Rename one item on its current volume. |
| `DEL files`, `rm files` | Delete files. Does not recursively delete directories. |
| `MD directory`, `mkdir` | Create one directory. |
| `RD [/S] [/Q] directory`, `rmdir` | Remove an empty directory, or its tree with `/S`; `/Q` suppresses the tree confirmation. |
| `DELTREE [/Y] directory` | Delete a directory tree; `/Y` suppresses confirmation. |
| `TYPE files`, `cat files` | Print file contents. |
| `CLS`, `clear` | Clear the grid and scrollback. |
| `ECHO text` | Print text. |
| `VER`, `HELP`, `EXIT` | Show the system version, command help, or close Terminal. |
| `START program [file]`, `START path`, `START URL` | Ask the desktop to launch a program or open a file, folder, shortcut or web address through its association. |
| `NET` | Show the network driver, MAC address, carrier and driver state. |
| `AUDIO` | Show left/right master volume and mute. |
| `AUDIO volume n`, `AUDIO mute`, `AUDIO unmute` | Request a master volume change; `n` is 0–100. |
| `TASKS`, `TASKS KILL pid` | List processes or request End Task. System processes are protected. |
| `DISPLAY` | Show the current display mode and available modes. |
| `MEM` | Show usable/free physical memory and kernel heap usage. |
| `DATE [/T]`, `TIME [/T]` | Show the date or time; supply a date or time to set it with the required authority. |
| `TZUTIL /G`, `/L`, `/S "zone ID"` | Read, list or set the time zone. |
| `SHUTDOWN [/S\|/R\|/A] [/T seconds]`, `REBOOT` | Shut down, restart or cancel a pending shutdown; REBOOT requests a restart immediately. |
| `SHUTDOWN /L`, `/H [/F]`, `/STANDBY [/F]` | Log off, hibernate or stand by when supported. `/F` skips application consent for hibernate/standby. |
| `TASKLIST`, `TASKKILL /PID pid` | List processes and sessions, or end a process; `/IM` selects by image name, `/T` includes children and `/F` forces termination. |
| `SYSTEMINFO`, `HOSTNAME`, `WHOAMI` | Show system configuration, computer name or the current account. |
| `LUA script.lua [args]`, `script.lua [args]` | Run Lua in this Terminal. |
| `LUA` | Enter interactive Lua; `.exit` returns to the native prompt. |
| `RUN program [args]` | Runs a native or Windows console program, or an MS-DOS program through the desktop's DOS session, with redirected standard streams. Enter sends an edited input line; Ctrl+Z then Enter sends EOF after queued input. Ctrl+C cancels the command. Use START to open a graphical window. |
| `REG` | Native registry QUERY, ADD, DELETE (/F required), IMPORT and EXPORT through libreg. Example: `REG ADD System\Tools Message STRING "hello world"`; integer/bool/hex literals may omit STRING. Native roots and file format, not Windows hive aliases or REGEDIT4. |
| `SCANREG [/BACKUP] [/COMMENT=text] [/FIX]` | Check the registry roots, restore a damaged root from the newest good backup with `/FIX`, or write a backup in the system SysBckup folder with `/BACKUP` (five kept). |
| `SCANREG /RESTORE [n]` | List the backups by date, or restore backup `n` (only after a Command prompt only start), then `REBOOT`. |
| `SCANDISK [d:] [/A] [/THOROUGH] [/AUTOFIX]` | Check a drive (default: the current one); `/AUTOFIX` repairs an idle data volume now or schedules a system/busy volume for the next start. |
| `CHKDSK [d:] [/F] [/R]` | Check a FAT volume; `/F` requests repair and `/R` also checks the surface. System or busy volumes are repaired at restart. |
| `DEFRAG d: [-a] [-v]` | Defragment a supported FAT volume, or analyze it with `-a`; `-v` adds detail. |
| `FSUTIL VOLUME DISKFREE d:` | Show total and free bytes on a volume. |
| `DISKPART [/S file]` | Open the partition command prompt or execute a script through the Disk Management service. |
| `COMPACT [/C\|/U] [/S[:dir]] [files]` | Show or change compression on writable NTFS volumes. |
| `SFC`, `SFC /UPDATE file`, `SFC /RESTORE file source` | System File Checker: list changed and deleted system files; keep a new version; restore the original from a source folder. |
| `WIN` | After a Command prompt only start: start the normal desktop. |

Paths may be relative, absolute POSIX paths, or drive paths such as
`C:\Documents\notes.txt`. `C:` maps to `/`; `D:` through `Z:` map to `/mnt/d`
through `/mnt/z`. `CD Computer` selects the virtual Computer namespace and
`DIR` there lists the mounted drives. `..` at a drive root stays at that root.
Drive-relative paths like `C:notes.txt` are unsupported.

Quote paths containing spaces. `*` matches any name suffix and `?` matches one
character in the last path component; matching is case insensitive. `*.*`
includes names without extensions. COPY, MOVE and REN refuse existing targets.
Directories copied by COPY/MOVE include their contents. A failed multi-item
command may have completed earlier items; read its error before retrying.

```text
CD C:\Documents
DIR *.txt
COPY "my notes.txt" backup.txt
MD Backup
MOVE backup.txt Backup
START ciuknote "my notes.txt"
AUDIO volume 70
```

Tab completes the current path, extending its common prefix when several names
match. Up/Down recall commands. Page Up/Down scroll the output; typing follows
the prompt again. Drag across output to select it, then press Ctrl+C to copy.
Ctrl+V pastes printable text into the input line. Right-click the grid for Copy,
Clear and Help. Input accepts UTF-8. The grid displays its supported Latin
and extra font characters and uses `?` for unsupported output characters.
History retains 200 commands and saves after each submitted line. On the
native layout it lives in the user's Settings folder as `.terminal_history`;
the compatibility layout uses `/Documents/.terminal_history`.

The desktop acknowledges START, AUDIO changes and TASKS KILL asynchronously.
“Requested” means the request was queued; a refusal is printed when the desktop
replies. Console Lua runs with LUA. DISPLAY queries the mode; date and time
changes require the appropriate authority. NET's carrier status describes the
cable link, without asserting Internet connectivity.

Lua uses the existing pinned Lua 5.4.8 port, linked into the same app. Standard
`print` and `term.print` write to the grid. `term.run` returns a command's output
text and status (zero or negative errno); it does not also print that output.
For example:

```lua
local text, status = term.run("DIR C:\\Documents")
assert(status == 0, text)
term.print(text)
print("Argument:", arg[1])
```

`arg[0]` is the script's absolute path, with arguments from `arg[1]`. Interactive
Lua keeps variables between lines, prints expression results and accepts
continuation lines for unfinished chunks. Ctrl+C interrupts Lua execution;
blocking library calls return before the instruction hook can observe it.
Lua file I/O uses the real filesystem and current directory. Standard `io`
file handles retain the port's behavior; use `print` or `term.print` for grid
output. Nested Lua invocation through `term.run`, EXIT and power confirmations
inside an output capture are refused. Captures and script input have a 1 MiB
limit.

## Pipes, redirection, variables and batch files

A command line may be several commands joined by `|`; each command's output is
the next one's input. `> file` replaces a file with the output, `>> file`
appends, and `< file` supplies the input. Quotes protect `|`, `<` and `>`.
The filters FIND, SORT, MORE, TYPE (without a file name) and RUN read the
input; other commands ignore it. Redirected and piped RUN input ends at the
end of the supplied data, including an empty file. With keyboard input, lines
are queued in order; if the queue is full, Enter keeps the current draft so
it can be retried when the child consumes more input. Child input does not
enter shell history or use path completion. Output redirection alone leaves
keyboard input available. A stage that fails still passes what it
printed (its error text) on, as COMMAND.COM did, and the line's status is that
of the last stage. Output is held in memory up to 1 MiB per stage.

`SET NAME=value` defines a variable, `SET` lists them, `SET NAME=` deletes one.
`%NAME%` and `%ERRORLEVEL%` are replaced before a line runs; an unknown name stays
as typed at the prompt and is empty in a batch file. ERRORLEVEL is the error number
of the last command (0 on success).

A command that names a `.BAT` or `.CMD` file (the extension may be left out)
runs it as a batch file with `%0` to `%9` and `%*`; `SHIFT` moves the arguments.
Supported: `@` and `ECHO ON/OFF` (the echoed line shows the folder and a `>`),
`REM` and `::`, `:label` with `GOTO label` and `GOTO :EOF`, `IF [NOT] EXIST name`
(wildcards allowed), `IF [NOT] ERRORLEVEL n`, `IF [NOT] a==b`, `FOR %v IN (items
and wildcards) DO command` (`%%v` in a file), `CALL file args`, `PAUSE` (waits for
a non-modifier key while servicing the GUI; Ctrl+C cancels the batch), `EXIT /B n`. Batch files nest 16 deep,
stop after 100000 steps and end with Ctrl+C.

`ATTRIB [+R -R +H -H +S -S +A -A] [files]` shows or changes the FAT attribute bits
of files (folders keep theirs). `LABEL [d:] [text]` sets or reads the volume
label; `VOL [d:]` reads it. `IPCONFIG [/ALL]` shows the adapter, link state
and IPv4 address; `/RELEASE` and `/RENEW` control DHCP. `NETSTAT` lists
connections, `NETSTAT -s` prints statistics, `NBTSTAT` queries NetBIOS state,
and `TRACERT host` traces a route. `NET USE` manages mapped drives,
`NET LOGON` validates a network logon and `NET TIME` reads or synchronizes
network time. `FORMAT`
uses G29's generation-checked removable-media formatter: `FORMAT A: /Q /FS:FAT12 /V:DISK YES`.
Without `/Q`, a full format checks the surface (floppy FORMAT TRACK included).
`/FS:EXFAT` (fx-usbstick round 4) formats a USB volume exFAT with the ported
exfatprogs 1.4.5 mkfs.exfat, e.g. `FORMAT E: /Q /FS:EXFAT /V:Stick YES`; an
exFAT label keeps its case and may have 11 characters of any script
(fx-usbstick round 5; a FAT label stays at 11 bytes). Without `/V:` the
volume keeps its own label. Disks over 2 TiB show their whole capacity and
are offered exFAT only, up to 256 TiB.
Omit `YES` to query capacity and see the warning without writing. Formatting
inside a pipeline/output capture is refused. The boot/fixed volume and unsupported
switches are refused. `PING` uses G26's raw ICMP controller (shared with TRACERT),
including sequence matching, timeouts and interruption. `RUN` and `REG` use the
native process and registry services described above.

`FDISK` displays disk and partition information, or creates, deletes and marks
partitions active. For example, `FDISK 1` displays disk 1; partition changes
require an explicit confirmation. On disk 0, FDISK can create a partition only
in unallocated space. It refuses changes to the system partition, active
partition, mounted or busy volumes, overlapping extents, and space beyond the
28-bit LBA limit. It does not resize existing partitions. Creating or changing
partitions can make data inaccessible; back up first. A restart may be needed
before a changed partition table is mounted.

`FORMAT d:` formats an unmounted fixed FAT data partition when supported;
`FORMAT A:` continues to format removable media. Formatting the system volume,
mounted or busy volumes, unsupported filesystems and unsupported switches is
refused. Use Disk Management for the graphical create, format and delete
workflow. Standard users and Guest cannot make partition or format changes.

## Administration and settings

The commands below use the same account, settings and service checks as
their graphical tools. An SSH session retains its authenticated user's
permissions. Use `command /?` for the available operations and arguments.

| Command | Use |
| --- | --- |
| `NET USER`, `NET LOCALGROUP` | List or manage accounts and group membership. Use `*` to enter a password without displaying it. |
| `NET SHARE`, `NET CONFIG` | Manage file/printer shares, access passwords, computer identity and sharing services. |
| `PROGRAMS LIST`, `PROGRAMS UNINSTALL name`, `PROGRAMS REPAIR name` | List, remove or repair registered programs. |
| `SETUP COMPONENTS LIST`, `SETUP STARTDISK [A:]` | Manage installed components or create a startup disk. |
| `SC QUERY`, `SC QC name`, `SC START name`, `SC STOP name`, `SC CONFIG name ...` | Query service status/configuration or change eligible services. |
| `SCHTASKS /QUERY`, `/CREATE`, `/CHANGE`, `/RUN`, `/DELETE` | Manage scheduled tasks, including repeated and advanced schedules. |
| `SETTINGS LIST`, `SETTINGS applet GET`, `SETTINGS applet SET key=value` | Read or change the user's Control Panel settings. Changes apply immediately when that user also owns the console session; otherwise they apply at the next logon. |
| `XCOPY source destination ...` | Copy trees with selection, attribute and overwrite switches; `/L` lists the proposed copies. |
| `CLEANMGR` | Free temporary, Recycle Bin or browser-cache space with the selected options. |
| `PRINTERS` | List printers, choose the default and control print queues. |
| `STARTUP LIST`, `STARTUP ENABLE name`, `STARTUP DISABLE name` | Control startup programs. |
| `BOOTCFG /QUERY` | Read boot configuration; `/STARTUP`, `/MENU`, `/SCAN` and `/SERIAL` change the next boot. |
| `POWERCFG /QUERY`, `/LIST` | Inspect power schemes; other switches change schemes, timers and supported power actions. |
| `DISPLAY3D`, `CIUKI-ACCEL STATUS`, `WATCHDOG` | Inspect display acceleration and hang-detection settings. Their help lists next-boot changes and diagnostic actions. |
| `LOGOFF [CONSOLE]` | End this session, or the same user's console session. |

DISKPART supports `list`, `select`, `detail`, partition creation/deletion,
`format`, `assign`, `extend`, `shrink`, `resize`, `cancel` and `rescan`.
Resize operations use the same FAT16/FAT32 limits as Disk Management. System
and busy-volume resizes run at the next start. Review its help and back up
data before changing partitions.
