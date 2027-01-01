# Replying to QWK mail

**Relay saves a local reply packet.** Composing, queuing and exporting leave the original QWK file unchanged. You choose whether to upload the exported file through a board's mail door.

## Try it with the sample

1. In a new tab press **F3**, then **O**. Select **Northstar.qwk** in the extracted Relay folder.
2. Open **After the last call** with **Enter** and press **R**. The reply goes to MARA in The Commons and references message 407. The fictional sender is GUEST.
3. Type your reply. **Enter** starts a new line. **Tab** switches between the subject and the body. Use the arrows, Home, End, Page Up and Page Down to move.
4. Press **Ctrl+S** or **F9** to queue the reply. **Esc** leaves the editor and asks before discarding changes.
5. Press **B** in the inbox or reader to review the Outbox. Select a reply and press **Enter** to edit it. **Delete** asks before removing it. **Esc** returns to mail.
6. Press **E** in the Outbox and choose a new file named **NORTH.REP**. This sample uses a fictional BBS. Keep it offline.

## Exporting real replies

Check the board, account, recipient, conference and privacy setting before exporting. A public reply may be visible to everyone in that conference. Private messages retain their private flag. **A REP file contains readable text, including any private replies.** Keep the archive in a private folder.

The Outbox is held in memory for the current packet in the current tab. Queue up to 64 replies. Export before closing the tab or replacing the packet. Successful export clears the queue. Canceling the Save dialog or choosing an occupied filename leaves your replies intact. Choose a new local filename ending in .REP. Relay never replaces an existing archive.

If you decide to post, connect to the same board with the account that downloaded the QWK file and follow that door's reply-upload instructions. Many doors expect the original board ID as the filename. If that name is already in use, choose a different folder. Check the board's receipt before uploading again to avoid duplicate posts.

## Compatibility

- Relay uses the packet's account and the original author's name. It keeps the conference and parent reference fixed. A short subject gets a single Re: prefix if it fits. You can edit the subject and the message body.
- Classic QWK supports up to 25 bytes for a subject or mailbox name. Relay accepts nonempty reply bodies up to 8,192 characters. Use printable CP437 characters. The CP437 byte for π represents a line break in a message body. Type pi instead. Automatic display wrapping leaves the actual lines unchanged.
- A board ID is taken from line 5 of CONTROL.DAT. Relay accepts one to eight ASCII letters, digits, hyphens or underscores and excludes reserved DOS device names. The output is a ZIP archive with one stored member named after the ID, such as NORTH.MSG. Standard 128-byte records carry the board ID, each reply header and the message text.
- Reading remains available when a packet lacks a usable board ID, a valid account or an unambiguous parent number. Relay declines replies to recognized control addresses and the packet's designated NetMail conference. Door-specific commands, new standalone posts, attachments and extended headers are outside this editor's scope.

The format follows Patrick Y. Lee’s [QWK Mail Packet File Layout](https://wmcbrine.com/mmail/specs/qwklay.html), sections 3.2, 3.9 and 4.2.
