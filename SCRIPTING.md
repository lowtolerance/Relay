# Relay menu scripts

A `.relay` file can navigate public menus **after you sign in**. Each outgoing response needs its own matching prompt. A script stays with the tab where you opened it. Opening the file or connecting to a board never starts the script.

1. On the home screen press **F4**. During a call use **Ctrl+Shift+F8**.
2. Press **O** and open a local file. Review every command, including the branches. The included **Relay-Example.relay** assumes that F opens the file area on a board showing “Main Menu”. Adapt the prompt and key for your board.
3. Once connected and signed in, open the script preview, press **F9** and confirm the destination and commands.
4. Use **Ctrl+Shift+P** to pause or resume. **Esc** stops the running script.

A first test can consist of a single wait. `wait 10 "Your choice"` finishes when Relay recognizes that prompt, without sending anything. If it times out, check the wording and cursor position before adding a response.

## Example

```text
wait 15 "Main Menu" or "File Areas" goto files
delay 250
key f
label files
wait 10 "File Areas"
repeat 3
    wait 5 "More?" or "End of list" goto done timeout done
    key space
end
label done
stop
```

Relay sends **f** only when it sees the main prompt. If you are already in File Areas, the alternate path skips that key. The last part advances at most three pages. An end marker or five seconds without a new page prompt finishes the script.

## Instructions

Use a plain ASCII file with one instruction per line. A UTF-8 byte order mark is accepted. Blank lines and lines starting with `#` are ignored. Double quotes enclose literal text. There is no escape or substitution syntax.

| Instruction | Behavior |
| --- | --- |
| `wait 15 "Your choice"` | Wait 1–120 seconds for a 3–96 character prompt containing a letter or digit. A timeout normally ends the script. |
| `wait 5 "More?" or "Finished" goto done timeout done` | Either clause can be omitted. When both prompts appear, the alternate wins. |
| `key f` | Send one printable character with its original case. Named keys include space, enter, esc, tab, up, down, left, right, home, end, pgup, pgdn and F1–F12. |
| `text "public text"` | Send 1–128 printable ASCII characters. |
| `line "help"` | Send text followed by Enter. |
| `delay 250` | Wait 1–10000 milliseconds. Between a wait and response this adds to the prompt stability period, inside the timeout. |
| `label done` and `goto done` | Branch to a later wait or stop. Use a unique label of up to 24 lowercase letters, digits and underscores, beginning with a letter. |
| `repeat 3` and `end` | Run the enclosed instructions 1–16 times. No nesting. Put labels outside the block. |
| `stop` | Finish. Reaching the end has the same effect. |

## What Relay checks

Relay looks for a public phrase on the cursor line, or immediately above an empty line when the cursor is in the first column. It ignores ASCII case, folds repeated spaces and checks word boundaries. It skips rows covered by images or containing concealed glyphs. A menu heading several rows above the cursor will not match. Use the actual input prompt.

Each send must follow a wait, optionally separated by one delay. The prompt must remain stable for at least 200 ms. Relay reads it again before sending. After a send, any prompt already visible must disappear before it can trigger another response. Boards that redraw an identical prompt without an observable gap may time out. Resume restarts the stability check.

A file can contain at most 16 KiB, 256 characters per line and 128 expanded instructions. All branches and repeats together may contain up to 32 responses totaling 1,024 bytes. Runs expire after ten minutes including pauses. An individual pause expires after five minutes.

**Keep secrets out of the file.** Scripts are readable plain text. Relay stops at common password and verification prompts, but it cannot identify every private prompt. Use Relay's dedicated SSH and login controls for credentials. Scripts have no access to saved passwords, local commands, files or additional connections. Any input sent to a remote board or shell can still have consequences. Run only scripts you have read and trust.
