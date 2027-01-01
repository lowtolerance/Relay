# Offline messages

A QWK packet is a local copy of messages from a BBS. Once the download finishes you can disconnect and read it on your own schedule.

## Try the sample

From the Relay home screen, press **F3** for **Mail**. Press **O** to open **Northstar.qwk** from the extracted Relay folder. The sample contains six fictional messages in three conferences. Press **/** and search for **ferry**. Open **After the last call** with **Enter** after leaving search, then press **T** to read the first reply.

| Key | Action |
| --- | --- |
| O | Open a packet |
| Up, Down, Page Up, Page Down | Move through the list or scroll the message |
| Tab | Cycle the conference filter |
| / | Search from the list |
| Enter | Read the selected message |
| Left or Right | While reading, move to the previous or next result |
| P | Follow the parent message |
| T | Follow the next message in the thread |
| Esc | Go back |
| R | Compose a reply while reading |
| F9 or Ctrl+S | Queue the current draft in this tab |
| B | Show the local Outbox |
| E | Export the Outbox as a new .REP archive |
| Delete | Close the packet and leave the file on disk |

## Get a packet

1. On a board with a QWK mail door, select the conferences you want and create a packet. Choose ZIP compression if the door offers a choice.
2. Finish the transfer to a local folder. Keep the downloaded packet private because it may contain personal mail and the account name.
3. Open the packet in Relay's QWK reader. Leave the archive intact. Relay reads its message data in memory without writing out its contents.

## Find a conversation

- Select a conference to narrow the list. A missing area name appears as **Area** followed by its number.
- Search matches a phrase in the subject, sender, recipient or body. Letter case is ignored for ASCII and paired CP437 letters.
- Thread links use message numbers and their reply references within one conference. A missing parent or an ambiguous message number does not connect to an unrelated post. Next in thread cycles through the linked posts in packet order. Following a reply or parent clears the search phrase if it would hide the target. The conference filter stays in place.

Relay presents the text as plain CP437, including accented characters and box drawing. It removes terminal escape controls and skips deleted or password-protected messages. A private flag identifies personal mail. It does not encrypt the download.

Relay leaves the original packet unchanged. You can [compose replies and export a local .REP archive](REPLIES.md). Uploading that file is a separate action. Reading offline does not update the board’s read pointers. Auxiliary index files, welcome screens, attachments and door commands are ignored. Extended QWKE metadata and alternate character encodings are outside this version's scope.

## If a packet will not open

Try a fresh ZIP-format download or reduce the number of conferences selected. A file named with a .qwk extension can use an unsupported compression format. The Windows reader accepts a single local .qwk or .zip on a fixed or removable drive. Network paths, links, cloud placeholders and alternate data streams are excluded.

| Item | Supported limit |
| --- | --- |
| ZIP archive | 32 MiB, single disk, up to 8,192 entries |
| Required entries at the root | CONTROL.DAT and MESSAGES.DAT, case-insensitive |
| Compression of required entries | Stored or DEFLATE, unencrypted, matching CRC-32 |
| CONTROL.DAT | 1 MiB |
| MESSAGES.DAT | 24 MiB, complete 128-byte records, up to 50,000 messages |
| Individual body | 1 MiB including padding |
| Wrapped display | Up to 65,536 rows per message |

## Source tests

Build tests/qwk.cpp with C++20 and zlib. Running the test with no arguments checks synthetic packets in memory. Add `--fixture Northstar.qwk` in an empty folder to write and reopen a fictional six-message packet with three conferences. Search for **ferry**, switch to **ANSI Studio** or follow the replies to **After the last call**.

See [QWK Mail Packet File Layout](https://wmcbrine.com/mmail/specs/qwklay.html).
