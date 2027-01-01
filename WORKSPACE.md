# Relay’s TAF interface

Start Relay or press **Ctrl+Shift+T** to open a new tab. Every tab has its own board search, offline mail packet and menu script. The home keys below apply to local pages. Live boards keep their normal function keys.

| Key | Destination | Try this |
| --- | --- | --- |
| F2 | Boards | Press /, type `nightline ssh`, press Enter to finish filtering and Enter again to review the connection. |
| F3 | Mail | Press O and open Northstar.qwk. Search for `ferry`, read the first message and use T to follow the thread. |
| F4 | Scripts | Press O and review Relay-Example.relay. Opening the file sends nothing. |
| F5 | [Art](ART.md) | Choose Meridian. Press I for SAUCE credits or Enter for the separate player. |
| F6 | Replay | Choose an existing Relay session recording. |
| F7 | Files | Inspect active and completed transfers across tabs. |
| F8 | [Settings](SETTINGS.md) | Try Orchid, choose Wipe and press S to save. |

## Appearance and motion

Use the arrow keys or mouse to preview changes. Press H to enter a six-digit RGB accent. The settings apply to Relay’s local TAF pages. Each remote board and ANSI file retains its own colors. Turn off the skyline to see more routes. Local navigation uses a short fade or wipe when enabled. Windows reduced-motion settings take precedence. Interacting during a transition moves immediately to the destination.

Relay avoids retaining old Mail and Scripts pages as outgoing animation images. Transfers, session switching and live screen updates do not use page transitions.

## Using Boards

Use the arrow keys, Page Up, Page Down, Home, End or the mouse wheel to move. Click a row to select it. Click the selected row again, press Enter or select Connect to check the address, account and profile in the native directory. Confirm there to dial. **D** opens the complete directory, including import and new addresses.

Use **Tab** or Left and Right to change the filter. **R** changes the sort order. **S** toggles a favorite, saving a public entry locally if necessary. Use **Esc** to clear a search or reset the list. The [catalog](DISCOVERY.md) works offline. The entries describe advertised services and availability may vary.

**Ctrl+Shift+X** puts a new or existing tab alongside the current one. **Ctrl+Shift+K** switches focus. **Ctrl+Shift+Z** expands the active pane. Narrow panes keep the selected address under the list. The details card appears when there is room.

## Reading and scripting

The [offline reader](QWK.md) opens local ZIP-format QWK packets in memory. On wider screens, the list shows an excerpt of the highlighted public message. Private bodies stay hidden until you open them. Press R while reading to [compose a reply](REPLIES.md). Press F9 to queue it locally, then E in the Outbox to export. Delete in the inbox closes the packet. Keep private packets and any captures you take in a safe place.

The [script viewer](SCRIPTING.md) is available during a call with Ctrl+Shift+F8. Wait for login to finish. Review the destination and every action. F9 asks before starting a script. Esc dismisses review or stops a running script. Ctrl+Shift+P pauses and resumes. Remote traffic continues behind review. A recording captures the remote display. The local script page is separate.

## Implementation

Relay embeds the TAF 1.7 JSX layout, paint, responsive sizing, width and screen code in a compiled Windows resource. The TAF tree supplies both visible cells and mouse targets. The original Relay skyline is generated locally at the pane’s aspect ratio and cached. The renderer receives a typed cell buffer and the artwork through the native Direct3D path.

The timeline and transition modules provide easing and a horizontal wipe mask, shared by the cell grid and clipped native images. A short-lived per-window timer advances each transition. The incoming page owns input as soon as navigation starts.

QuickJS runs this fixed local bundle on the UI thread when the local view changes. It has no file or network bindings, module loader or access to the credential store. Model text is parsed as JSON data and control characters are filtered before painting. Script files go through the separate bounded menu interpreter. A live BBS cannot supply interface JavaScript.

Window management, tabs, account and connection editors, file pickers and confirmation dialogs remain native Windows controls. Live terminal output, keyboard handling, graphics and audio continue through the C++ session engine. If local presentation fails, Ctrl+Shift+D opens the native directory.

## Rebuilding the interface

The source package includes the generated ui/relay.js. Normal Windows builds need no TAF checkout or installed JavaScript runtime to use that file. To edit the interface, change ui/relay.jsx or ui/horizon.js, then regenerate from the repository root with the matching TAF checkout. This build used TAF experimental 1.7 at `afe3e5fe0fda41f6e529fa6d34e2ebc1ecb33847` and esbuild 0.28.2 installed in that checkout. The manifest ui/modules.json records the digests of the TAF inputs.

```powershell
$env:RELAY_TAF_ROOT = (Resolve-Path ..\TAF).Path
node ui/build.mjs
node --test tests/taf-ui.mjs
.\build.ps1
```

The UI tests exercise the embedded bundle without a server. The Windows hub test uses the real window procedure, a temporary profile, a fictional packet and Direct3D captures. The independent engine test reports warm layout time for a fixed model. It excludes GPU presentation, remote rendering and network latency.
