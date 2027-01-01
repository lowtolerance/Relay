# SSH key sign-in

Relay can use a private key file for an SSH board that already has your matching public key. Settings belong to one host, port and SSH username. Other accounts on the board can use different keys or passwords.

1. Connect once and compare the displayed SHA-256 host fingerprint with a trusted copy from the sysop. After accepting a match you can cancel the password prompt. A key-only board may end the first call before sign-in.
2. Open **Directory** with **Ctrl+Shift+D**, choose the board, enter your SSH username and select **SSH key...**. You can also use **Login and recording → SSH identity file…** from the session menu.
3. Choose your local private key, check the account, host fingerprint and path, and confirm. The setting applies to the next call.
4. Connect. For an encrypted file, enter the key passphrase in **Relay / Unlock SSH private key**. Never enter it into the terminal, a remote form or an SSH challenge.

To change or remove an association, open the same setting. Choose **Yes** to replace it, **No** to remove it or **Cancel** to leave it unchanged. Removing the association enables normal SSH password and challenge sign-in again, including any existing saved password preference. Removing a board from the directory also clears its associated path. Neither action changes the file.

## What Relay uses

- Relay stores the absolute path and the board's host fingerprint in the local board settings. The path is readable there. Relay does not copy, generate, upload or rewrite your private key. It reads the selected file afresh on each call, so keep that path under your control.
- Relay checks the pinned server key and the server's offered authentication methods before reading the file or requesting a passphrase. A changed host key or forgotten pin blocks key sign-in. Verify any change with the sysop before removing the association, establishing a new pin and reselecting the file.
- The passphrase unlocks the file locally for one connection. It is never sent to the board or saved in the password vault. Relay clears its own temporary buffers after use. The board receives a public key and a signature during successful key authentication.
- Select a regular local file of at most 256 KiB. Network paths, mapped network drives, links, junctions, offline placeholders and alternate streams are refused. Keep files outside synced or redirected folders. Protect them with Windows file permissions.
- OpenSSH and PEM armor are recognized. Actual algorithms and encryption formats depend on the linked libssh2 and crypto backend. The loopback fixture covers Ed25519 OpenSSH and ECDSA P-256 encrypted PEM and PKCS#8. A public `.pub` file, PuTTY `.ppk`, SSH agents and hardware tokens cannot be selected as usable identities in this release.
- This mode requires successful public key authentication. A missing or unreadable file, wrong passphrase, rejected signature, anonymous login or password-only server ends the attempt. There is no automatic fallback to password, keyboard-interactive or multi-step SSH authentication. Separate BBS login steps still run inside the terminal after successful SSH sign-in, if configured.

## Tests

Build `tests/ssh_key.cpp` with C++20 and the `src` include path for the armor, pin and file policy tests. Build `tests/key_pair.cpp` with `src/network.cpp` and the normal SSH libraries. from the repository root with the Node `ssh2` package installed, run `node tests/key_pair.mjs build/key_pair.exe`.

The fixture binds to IPv4 loopback and generates independent disposable host and client keys. It verifies actual client signatures, counts prompts, and checks shell data. It exercises plain and encrypted OpenSSH including Windows line endings, encrypted SEC1 and PKCS#8, key rejection, mismatched and untrusted hosts, missing pins, Telnet rejection, challenge-only and anonymous servers, cancellation, wrong passphrases, and malformed or missing files. Temporary files are removed after each case. No real credential or user profile is needed.

The network worker uses the [libssh2 in-memory public key API](https://libssh2.org/libssh2_userauth_publickey_frommemory.html) with a stable buffer across nonblocking retries. Its [authentication-method probe](https://libssh2.org/libssh2_userauth_list.html) can itself result in anonymous authentication, which this mode explicitly rejects.
