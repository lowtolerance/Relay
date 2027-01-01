# Relay file transfers

## Manager for all tabs

Open **Transfer manager** from the right-click menu or press **Ctrl+Shift+J**. The top group shows active jobs, followed by finished jobs. Toggle **Active only** to filter the list.

1. Select the tab where the board is ready. In the manager, check the destination at the bottom and choose the matching protocol. **Upload** and **Receive** act on the current tab. The highlighted history row has no effect on the destination.
2. Select a running job for a file count, byte count, elapsed time and protocol status. Double-click a row or use **Go to tab** to return to its original session. A closed or replaced session has a dash in place of its tab number.
3. **Cancel transfer** asks before canceling the selected job. Relay checks the original transfer ID after confirmation. A new connection or a replacement job in the same tab cannot be canceled by an older request. Esc inside the terminal cancels that tab’s active transfer.
4. **Clear finished** removes completed, canceled, disconnected and failed records from the manager. It leaves files and active jobs alone. Closing the manager leaves transfers running. Closing the terminal window disconnects its calls.

Each tab can transfer one batch at a time. Different tabs can transfer simultaneously. The window keeps 192 finished records in memory, including those from closed tabs. Use separate download folders for independent jobs, especially XMODEM.

**Progress** refers to the current file and includes any verified resume offset. **Wire rate** is the average number of file-protocol bytes per second in the transfer direction, including control frames, retries and padding. It excludes SSH, Telnet and network framing. A very short transfer may finish before the timer advances.

## Choosing a protocol

Start the board's file transfer menu, choose a file or an upload slot there and select the same protocol in Relay. Use a dedicated download folder with room for the entire batch. Use binary mode on both ends. Wait for transfer completion before returning to the board's prompts. A board may repeat its receiver handshake while you choose an upload.

| Mode | Supported behavior | Limitations |
|---|---|---|
| XMODEM | Single file, CRC16 or checksum. Receives 128-byte and 1,024-byte blocks. Sends 128-byte blocks. | Downloads are named `download.bin`. XMODEM carries no reliable final byte count. Relay keeps all padding, so use a separate size or hash when exact length matters. |
| YMODEM | Batch transfer, 128-byte metadata or 1K metadata, mixed block sizes, CRC16, exact size when supplied, retries. | Requires the batch format and CRC handshake. |
| YMODEM-G | Streaming data blocks with flow control, batch header and EOT handshakes. | A corrupt block aborts the transfer. Use only with a reliable, binary-clean link. |
| ZMODEM | Incoming hexadecimal ZRQINIT detection with CRC validation, user-approved receive, batches, CRC16 and CRC32, recovery by position, verified partial download resume. | A classic binary or hex peer is required. No remote execution, directory trees, compression, text conversion or automatic upload. |
| Kermit | Basic short-packet binary transfer in both directions, file batches, control quoting, type-1 checks. | No extended packets, sliding windows, run-length compression, text conversions, attributes or server commands. |

## Saving a download

- Incoming names are limited to ordinary printable ASCII basenames of at most 200 bytes. Paths, alternate streams, device names, leading dots or spaces and trailing dots or spaces are rejected. This intentionally excludes bidirectional controls and non-ASCII filenames. The chosen parent directory can contain Unicode.
- Each download is written to a sibling file ending in `.part`. Existing complete files are never replaced. The engine refuses to open a partial through a symbolic link, Windows reparse point or multiple hard links. After closing the completed partial file, publication fails if the destination already exists.
- To resume ZMODEM, leave the previous partial in place and select resume. Relay requests a CRC32 over the existing prefix and requires the same result before appending. The sender must advertise a file length and support ZCRC. If the sender cannot verify the prefix, move the partial somewhere safe and start a fresh download.
- For other protocols, a cancelled partial must be moved or manually deleted before retrying the same filename. Do not treat an incomplete file as a successful download.
- Only choose files you mean to send. Check downloads before opening them. Files are not automatically executed or extracted. Transfer checksums detect accidental errors and do not establish the sender's identity.
- Limits are 256 files per batch, four hours per transfer, file sizes up to 4 GiB minus one byte and at most 4 GiB minus one byte of newly received file data per batch. Kermit filenames must fit a short packet after quoting. The queue is in memory for the current connection.

## Verification

Run the portable regression suite from the repository root.

```sh
g++ -std=c++20 -Wall -Wextra -O2 tests/transfers.cpp -o transfer-tests
./transfer-tests
```

The suite exercises binary bytes and fragmented input for all five modes, including empty batch members, sequence wraparound, duplicate XMODEM blocks, corrupt frames, ZMODEM resume acceptance and rejection, name and collision checks, cancellation, remote-command rejection and delivery of terminal bytes after a transfer.

Local Linux interoperability checks used a 16,387-byte binary fixture containing every byte value, transferred across an isolated socket pair or pseudo-terminal. Debian's lrzsz 0.12.21rc peers successfully sent and received XMODEM, YMODEM and ZMODEM, including a ZMODEM resume from byte 1,324. XMODEM retained the standard 125 trailing padding bytes. The lrzsz batch sender also completed a YMODEM-G download into Relay. The YMODEM-G upload direction was checked against Relay's own receiver only. C-Kermit 10.0.416 Beta.12 sent and received the same fixture in binary mode. These checks exercise the portable transfer engines independently of the Windows calling interface.

Reference documents include the [Kermit protocol manual](https://www.kermitproject.org/protocol/kproto.pdf), [X/YMODEM protocol reference](https://android.googlesource.com/platform/external/syslinux/+/refs/heads/oreo-m7-release/com32/libupload/ymodem.txt) and [Tera Term ZMODEM reference](https://github.com/TeraTermProject/teraterm/wiki/ZMODEM-Protocol).
