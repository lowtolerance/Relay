# Board directory and split view

Press **D** on Boards or **Ctrl+Shift+D** from a new tab to open the full directory. To start with a specific entry, highlight it on Boards and press **Enter**. Find a board by typing part of its name, group or address. Favorite entries appear first. Select the protocol before entering a custom port and choosing a terminal profile. Use **Save board** to keep an entry without dialing.

## The board card

The card follows the address and account being edited. Changing a label or group keeps its history. SSH and RLogin accounts and WebSocket routes have separate identities. A serial entry uses the COM name and line speed.

| Control | Result |
| --- | --- |
| Choose ANSI | Reads a local ANSI file and stores a 320 × 160 thumbnail. The source file is unchanged. |
| Clear art | Removes the assigned artwork. The built-in Signal artwork fills an empty card. |
| Save last screen on disconnect | Starts off. After confirmation, the next eligible call can replace the artwork with an encrypted screen preview. Turning it off deletes that preview. |
| Clear call history | Clears the saved preview and totals. Keeps custom artwork and the preview preference. |
| Keys and preferences | Saves a separate keyboard, display and sound profile for the current endpoint. |

The call counter updates when a connected session ends and the board is still saved. Time begins at connection, not when you open the dialog. The displayed date is the local disconnect time. Traffic counts incoming payload, excluding transport overhead. The board address, counts, time and byte totals are readable in boards.ini. Clear the history after the call if you want to remove its totals.

Last screens can include private messages or echoed text. Anyone using your Windows login can view them in Relay. Preview capture skips scrollback, an unfinished automated login, and an active transfer at shutdown. It cannot recognize every private prompt, especially during manual login. Keep the option off for sensitive sessions. Screen thumbnails, selected artwork and shortcuts use separate Windows DPAPI files. Removing an entry clears its associations. A recording is a separate unencrypted file.

## Two calls at once

1. Connect in a tab, then press **Ctrl+Shift+X**. With one tab, Relay opens a second one and puts the cursor there. With several, Relay shows the next available tab alongside the current one.
2. Press **Enter** in a new pane to dial. Click inside a pane or press **Ctrl+Shift+K** to move keyboard focus. Use the tab strip to switch without sending a mouse event to a board.
3. Drag the divider or press **Ctrl+Shift+Y** for a stacked layout. Fixed terminal profiles preserve their grid. Fit window can send a resize to the remote application.
4. Press **Ctrl+Shift+Z** to expand the selected pane. Other calls stay open. Closing a pane with **Ctrl+Shift+Q** expands the survivor.

Relay shows two panes per window, with up to twelve tabs. Each session retains its own input modes, terminal, scrollback, transfer queue and recording. Both can play sound. For a quiet second pane choose its sound settings in **Ctrl+Shift+E**.
