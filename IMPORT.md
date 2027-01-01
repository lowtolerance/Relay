# Bring a SyncTERM directory into Relay

1. Open the **Board directory** and choose **Import SyncTERM…**. Select a plain-text `syncterm.lst` or compatible INI list. The usual Windows locations are `%APPDATA%\SyncTERM\syncterm.lst` for a personal list and `%ALLUSERSPROFILE%\SyncTERM\syncterm.lst` for a shared list.
2. Review the proposed board names, endpoints, SSH usernames and terminal profiles. Highlighted rows are selected. Click a row or press Space to toggle it. The preview reports duplicate, unsupported and invalid counts.
3. To import a subset, choose **Clear shown** with the filter empty. Type a name, address or profile in **Filter**, then use **Select shown**. Changing the filter keeps earlier selections. Relay selects up to the available space in its 1,024-board directory.
4. Set a group, keep **SyncTERM**, or leave it blank. Choose **Import selected**. Canceling leaves the list and directory unchanged. Importing never connects to a board.
5. Search for the new group in the directory. Enter an SSH username if one was missing. Verify an unfamiliar host fingerprint with the operator before signing in. Telnet sends data in clear text.

## What transfers

Relay reads named INI sections. It accepts UTF-8, UTF-16 with a byte-order mark, and CP437 when an unmarked file fails UTF-8 validation. Each file is limited to 16 MiB and 25,000 sections. Encrypted lists are unsupported. Keep any plaintext copies private.

| SyncTERM setting | Relay behavior |
| --- | --- |
| Section name | Board name, up to 64 UTF-16 code units |
| Address and Port | DNS name, IPv4 or IPv6. Also accepts bracketed IPv6, explicit ports and simple SSH or Telnet URLs without credentials |
| ConnectionType | SSH (5) or Telnet (3). Defaults to SSH if no type or scheme is given. Default ports are 22 and 23 |
| UserName | SSH only, up to 128 UTF-16 code units |
| ScreenMode, Font, TerminalType, RIP | Closest matching profile, including ANSI CP437, RIPv1, PETSCII, ATASCII, VT100/220/320, CTerm and xterm variants |
| Other options | Ignored, including passwords, keys, fingerprints, local paths, login automation and scripts |

The normal ANSI fallback is 80×25. Tall 80-column screens use 80×50 and wide screens use 132×43. Commodore modes use 40×25 or 80×25. Atari 8-bit modes use 40×24. Font files, custom palettes and exact geometries do not migrate. Review the preview before accepting these approximations.

Unsupported transports such as raw, RLogin, SSH without authentication and TelnetS are skipped. So are Prestel, BBC Mode 7 and Atari ST screen modes. Conflicting ports, ambiguous repeated fields, reserved delimiter characters, invalid addresses and embedded URL credentials disqualify a row. Relay does not follow includes or interpret escape sequences.

Duplicate matching uses the protocol, normalized host and port. DNS case and a final dot are ignored and IPv6 addresses are compared in canonical form. Distinct nonempty SSH usernames are case-sensitive. A blank SSH username conflicts with every account at that endpoint. Earlier entries win, with existing Relay entries taking precedence. Import never evicts boards or replaces saved labels.

## Backups and recovery

Relay opens the selected list for reading only. It stages new board and label rows in a copy of the local UTF-16LE `boards.ini`, validates the staged tables through Windows, then checks the original again before publishing. Existing settings, comments, bookmarks and host pins remain in place. Import leaves the credential vault alone. If Relay detects conflicting metadata or a changed board table, reopen the directory and preview again.

A successful import displays a backup path under `%LOCALAPPDATA%\TAF Relay Native` named `boards.pre-import-*.bak`. To undo the import, close Relay, save a copy of the current `boards.ini`, then copy that backup over `boards.ini`. This also rolls back later changes to other settings in that file. Treat backups as private because they include the original directory, usernames and host pins.

## Verification

`tests/import.cpp` checks the portable parser and uses an isolated temporary directory for Windows persistence tests. All addresses and secrets are synthetic. Run the Windows suite with `classic-tests.ps1` or compile the parser checks with a C++20 compiler on Linux.

Format references include the [SyncTERM list file guide](https://sourceforge.net/p/syncterm/wiki/ListFiles/), [board list reader](https://github.com/SynchronetBBS/sbbs/blob/master/src/syncterm/bbslist.c) and [connection tables](https://github.com/SynchronetBBS/sbbs/blob/master/src/syncterm/conn.c).
