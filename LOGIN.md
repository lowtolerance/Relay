# Login steps

A login sequence answers familiar board prompts after the SSH or Telnet connection opens. It starts disabled. Build a script of up to 12 steps from visible prompts, public responses, optional steps, forward branches and waits. Every response needs its own matching prompt. The script never loops, dials a board or runs a local program.

## Set up a guest login

1. Call the board manually first. Check whether it offers guest access and note the exact text just before the input cursor.
2. In the directory, choose that host, port, protocol and SSH username where applicable. Open **Login automation**.
3. Choose **Guest example**. The example waits for `Login:` and sends `guest` followed by Enter. Replace the prompt and public handle if the board uses different wording.
4. Leave **Backspaces first** at 0 normally. If that board echoes a cursor report such as `[1;1R` in the name field, choose a small number sufficient to erase it, up to 16. This option sends that many Backspace keys before the handle, even when the field appears empty. Relay declines to overwrite an unrelated name or response.
5. Choose **Run after connecting to this board** and save. Connect again. If the prompt differs or the board has changed, use manual input and adjust the sequence for the next call.

For a second step, choose **Add step** and enter a prompt such as `Press Enter to continue`. Select **Enter only**. Use **Duplicate** for a similar step or **Up** and **Down** to change the order. Forward jumps follow their target steps. Change a jump first if a move would make it point backward or if you want to remove its target. Removing every step and saving clears the sequence. Clearing the Run checkbox keeps the settings without sending anything on the next call.

During a call use **Ctrl+Shift+P** to pause or resume. **Esc** cancels active login steps. Typing a response manually also stops the sequence. Edits made during a call apply on the next connection. The status bar shows the current step number. “Login script finished” means the sequence ended. Check the board’s response to confirm that you signed in.

## Handle different welcome screens

Some boards display an extra welcome prompt only on the first call. Here is one way to handle both paths. Use the board’s actual wording and choose **Run after connecting to this board** only after reviewing each action.

| Step | Wait for prompt | Then do this | Additional settings |
|---|---|---|---|
| 1 | `Press Enter to continue` | Enter only | **Optional**, timeout 3 seconds |
| 2 | `Login:` | Handle + Enter | Public input `guest`, **Or match** `Handle:`, **Use the same response**, extra delay 250 ms |
| 3 | `Show bulletin?` | One menu key | Public input `N`, **Or match** `Main menu`, **Finish without sending** |

If the board goes straight to `Handle:`, Relay skips the optional first step. It waits for the prompt to stay visible for 420 ms before sending the guest name. At step 3 it sends one key for the bulletin question or ends quietly when the main menu appears.

- **Or match** accepts one alternative per public prompt. If both match, the alternative takes priority. **If matched** can reuse the primary action, finish silently or jump to a later step. Add the target step before choosing it in the list. A jump skips the current action and tests the destination’s own prompt, which may already be visible.
- **Optional** skips the step on timeout. It can also skip ahead immediately after a later prompt is stable. Relay looks through consecutive optional steps up to the first required prompt or a timed delay. It never scans past that boundary. A required prompt timing out stops the script.
- **Wait for text without sending** advances when a prompt appears. **Timed delay without sending** pauses for 1–10,000 ms, then the next step reads the current screen. Use a timed delay between separate responses only when the board needs it.

## Response choices

| Choice | Sent to the board |
|---|---|
| Handle + Enter | A public name followed by carriage return, optionally preceded by a bounded number of Backspace keys |
| Enter only | A single carriage return |
| One menu key | One printable ASCII character, including Space, without Enter |
| Menu command + Enter | A public command followed by carriage return |
| Saved BBS password + Enter | The separately authorized BBS password over a pinned SSH connection, followed by carriage return |
| Wait for text without sending | Nothing. Continue after a stable match |
| Timed delay without sending | Nothing. Continue after a fixed duration |

Only use public input for non-sensitive text. A board can display a matching prompt deliberately. Telnet traffic is unencrypted. A command that posts, deletes or purchases something can have real consequences. Keep login sequences limited to sign-in and predictable menu navigation.

## SSH and BBS passwords

SSH authentication happens before login steps. A board can ask for a second password after SSH connects. For that case, verify and save the SSH host fingerprint first. Under the same SSH username, choose **BBS password after SSH sign-in** in the saved-password settings. Enable the separate permission to send that password from a login sequence. Use a different password from the SSH password.

Add a **Saved BBS password + Enter** step and enter the complete prompt exactly as shown, such as `Password:`. The entire cursor line must match, with no typed characters after the prompt. It must contain password, passphrase or passcode and end with a colon or question mark. A password step accepts no literal input, alternate prompt or optional setting. The sequence can use one saved password at most. A missing or mismatched pin prevents a password sequence from starting. An unavailable BBS credential stops the sequence without retrying.

Windows protects the sequence under the current user account in the LoginV1 section of boards.ini. The encrypted record is bound to the protocol, host, port and username. It contains the action type for a saved password, with the credential held separately. Relay reads existing 0.7 plans and retains the older storage format for simple sequences of six or fewer steps. A script using new features requires Relay 0.8 or later. The receiving board controls what it echoes. Avoid recording a session if it could display sensitive input.

## Timing and limits

- The default timeout is 5–120 seconds per prompt. Set an individual step to 1–120 seconds or 0 to use the default. Pausing suspends the timeout for up to five minutes. Resuming checks the current screen again. Aborting or timing out leaves the connection open for manual use.
- Relay reads the decoded cursor line. A public prompt may also be on the line immediately above an empty input line. Matching ignores ASCII case and extra spaces. Handles require a prompt ending at the input field. For public keys and commands, use a distinctive substring. Password matching is stricter.
- A prompt must remain stable for 170 milliseconds plus any extra delay (0–10,000 ms). Allow enough time for both before the timeout. A changed prompt restarts this check. A repeat prompt that is already visible when the previous response goes out must disappear and return before it can trigger another step.
- Prompts use 3–64 printable ASCII characters. Public handles and commands accept at most 32 characters. Escape sequences, embedded line breaks, regular expressions and substitutions are unsupported.
- Relay skips image-covered screens and does not search scrollback. Prompts drawn as images, split over multiple rows or rapidly replaced may require manual sign-in.

## Verification

From the repository root, run the portable checks with C++20 and zlib.

```sh
c++ -std=c++20 -O2 tests/login.cpp src/terminal.cpp -lz -o /tmp/relay-login
/tmp/relay-login
```

A Windows build of this test also requires crypt32. It checks encrypted settings, binding to one board and deletion in an isolated temporary INI. The portable tests feed a real terminal fragmented ANSI prompts and exercise the response policy with simulated sends and credentials.

## Worked example from a guest call

On Vertrauen, the ANSI login flow presented a page pause before the guest prompt. These settings handled the pause and also allow the board to go directly to login.

| Step | Wait for | Alternative | Response |
|---|---|---|---|
| 1 | More? Yes/no | Login: | Enter only on the primary prompt. On the alternate prompt jump to step 2 without sending. |
| 2 | Login: | Leave blank | Handle + Enter with the public handle guest and an extra 180 ms delay |

Check the prompts before enabling a script, as boards can change. The Windows Source BBS used a different prompt ending in "real name:". In the tested ANSI flow a guest handle was accepted with 10 initial backspaces. Use this only if you need to clear an echoed cursor report. Relay stopped at that board’s password prompt. Never put a password in a public response.
