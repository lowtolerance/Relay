# Workspace settings

Open a new tab with **Ctrl+Shift+T** or return to a local Relay page. Press **F8** or choose **Settings**. Compact windows label the tab **Setup** or **Set**. A live terminal keeps its function keys.

Use **Up** and **Down** or **Tab** and **Shift+Tab** to select a row. **Left** and **Right** change its value. Click a row to cycle through choices or click a specific swatch in the expanded layout. The settings page previews each change immediately.

| Row | Options |
| --- | --- |
| Theme | Nightfall, Orchid, Ember, Fern, Glacier or Paper. Paper uses dark text on a light background. |
| Accent | The theme's original color, seven preset colors and a custom RGB value. |
| Transition | Off, Fade or Wipe. Relay starts with transitions off when Windows reports that client area animations are disabled. |
| Duration | 110, 180, 260 or 360 milliseconds. Off keeps your selected duration for later. |
| Skyline | Show the Relay artwork on Boards when space permits, or hide it to fit more rows. |

**S** saves the preview for local pages. **Esc** returns to Boards and drops unsaved edits. Switching to another workspace page also drops unsaved edits. **R** previews the defaults. Press **S** to keep them. When two tabs edit the same settings, Relay asks you to reopen a stale preview before overwriting a newer save.

## Choose a custom color

1. Press **H** or click the **#** chip.
2. Enter six hexadecimal digits, such as `73F5DB`. Omit the # sign. Use the keyboard or click the on-screen digits. Backspace removes one digit.
3. Compare the requested color with the displayed color. If needed, Relay shifts the accent toward the theme's text color to keep labels readable. It remembers the original RGB value so changing the theme can restore the exact shade.
4. Press **Enter** to preview the result or **Esc** to dismiss the color editor. Press **S** on the settings page to save.

## Board settings

The workspace palette covers local pages. ANSI art and remote sessions retain their own colors. The small board list in the settings preview is a fixed sample.

**D** opens the [directory](DIRECTORY.md) for connections, accounts and login options. **K** opens [keys and preferences](PREFERENCES.md) for the board selected on the Boards page. Save changes in each of these dialogs separately.

Workspace settings are stored under **Workspace** in `%LOCALAPPDATA%\TAF Relay Native\boards.ini`. New windows load the saved appearance. Reopen Settings to refresh a previously open window.
