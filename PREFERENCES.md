# Board preferences and shortcuts

Open **Keys and preferences** from the board directory or press **Ctrl+Shift+E** in a session. Check the connection at the top before saving. Settings follow the protocol, host, port and SSH or RLogin username or WebSocket route. Renaming a board or moving it to a different group leaves its settings intact.

## Set up a board

1. Check **Save display and sound for this board**.
2. Pick a font and a display speed. **Unlimited** disables baud emulation. Use it for interactive graphics. Choose a lower rate for slow text reveals.
3. Select scanlines, bloom, phosphor persistence, VSync, terminal bell, ANSI music and board effects, or FM voice.
4. Choose **Save**. The session shortcut applies changes to the current session. The directory loads saved settings when connecting.

Uncheck **Save display and sound for this board** and save to restore normal settings while keeping your shortcuts. While a board override is active, quick changes from the terminal menus are temporary. Use the preferences dialog to keep them.

## Map a key

Select a function key from **Shortcut**, pick an **Action** and choose **Save**. You can edit several rows before saving. Relay offers F1 through F12 alone or with Shift, Ctrl or Alt. Alt+F4 stays available to close the window. Other Relay shortcuts, including tab navigation, stay available.

| Action | What pressing the key does |
| --- | --- |
| Default or Clear key | Inherits a shared shortcut if enabled, otherwise sends the normal key. |
| Original key | Sends the normal key even if a shared shortcut exists. |
| Ignore key | Consumes the shortcut and sends nothing. |
| Text macro | Sends the literal public text you entered. |
| Named key | Sends one terminal key, such as Page Down, F5, Ctrl+G or Backspace. |

For a board that wants a backspace byte instead of DEL, set **Shift+F2** to **Backspace (BS)**. For a frequently used menu command, set **F6** to **Text macro** and type the command. Leave off the final line break to review it before pressing Enter. Some menus act immediately on a single letter.

- Macros accept up to 512 printable ASCII characters and line breaks. Each line break counts as one Enter. Relay asks for confirmation before sending any macro with Enter or more than 300 characters. The default answer is **No**.
- A binding runs once per press. Holding a mapped key does not repeat the macro. Mappings pause during file transfers and Kitty keyboard reporting. Using a mapping interrupts login automation.
- Macros send input to the connected board. They do not execute local commands, evaluate escapes, or substitute credentials. A remote shell can act on that input. Use the password manager for secrets. Macro text is visible in the editor and the board may echo it into recordings or screen captures. Telnet and plain WebSocket traffic is unencrypted.

## Share shortcuts between selected boards

Choose **Edit shared shortcuts**, edit the shared list and save. The shared editor saves separately, even if you later cancel the board dialog. For each participating board, check **Use shared shortcuts on this board** and save. Board mappings take priority. Shared changes reach other open sessions when they reload preferences or reconnect.

Relay stores board preferences and shared shortcuts in separate Windows DPAPI files under `%LOCALAPPDATA%\TAF Relay Native`. They belong to the Windows login that saved them. Removing a directory entry clears its preferences and leaves shared shortcuts available to other boards. To delete the shared list, clear all assigned keys in the shared editor and save. Unreadable data disables the affected settings. The editor asks before you replace it.

## Tests

From the repository root, compile `tests/preferences.cpp` with C++20 and the `src` include path. The portable checks cover all 47 shortcuts, precedence, terminal encoding, line normalization, confirmation thresholds and malformed records. On Windows, link the compiled `relay.rc` resource, Crypt32, Shell32, User32, Ole32 and UUID. Run the resulting executable without arguments in an interactive session. It drives its own dialogs and checks DPAPI, board isolation, corrupt files, save and cancel, and both responses to the multiline confirmation. It uses a fresh temporary folder and no remote connections.
