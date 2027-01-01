# Saved passwords

Relay can store two independent passwords for an SSH board. Verify the board's SHA-256 host fingerprint against a trusted copy from its operator on your first connection. The saved passwords dialog shows the account, endpoint and pinned key.

1. Choose **SSH sign-in** for the server's SSH password, or **BBS password after SSH sign-in** for a separate prompt inside the board.
2. Enter the new password. The dialog never displays a stored password. Changing the password type clears unsaved input.
3. Enable automatic use only if you want it for this account and password type. Both options start off. Click **Save** or **Update**. Changing only the checkbox leaves the password unchanged when the edit field is blank.
4. To delete one password, select its type and click **Forget**. Confirm the deletion. The other type is unaffected.

Relay never makes a saved password available on a Telnet connection. SSH keyboard-interactive challenges require manual answers, including challenges labeled “SSH password” by the server. Login scripts have access only to the separately enabled BBS password over SSH. A BBS can see or echo any response you send to its prompt. Use a distinct password and check the script's prompt match carefully.

## Storage and scope

Windows protects each entry with current-user [DPAPI](https://learn.microsoft.com/en-us/windows/win32/api/dpapi/nf-dpapi-cryptprotectdata). The opt-in setting is inside the protected record. Each credential has a separate `credential-*.dpapi` file beside `boards.ini` under Local AppData. File names use a SHA-256 digest of the account identity. The protocol, lowercased host, port, exact username, password type and pinned SSH key are required for successful decryption. Changing the display name or terminal profile does not change the account.

If the verified SSH key and stored pin disagree or the encrypted record is unreadable, Relay withholds the password. Verify a changed key independently before trusting it, then replace any affected passwords. Forgetting a host key alone does not erase the encrypted files. Use **Forget** to remove a password, including an entry whose previous host key is unavailable.

Saved passwords are excluded from board exports. Windows account protection does not defend against software running as you. Relay clears its temporary credential buffers and writes only encrypted records to disk. Deletion cannot remove prior system backups. For migration, enter new credentials after verifying the destination board.

## Validation

The Windows test `tests/vault.cpp` redirects Local AppData to a fresh temporary folder. It uses only synthetic credentials and host fingerprints. Checks cover manual consent and automatic use, distinct roles, port and username binding, key changes, copied and truncated records, replacement, deletion and absence of plaintext passwords in the test folder. It requires the standard Windows libraries, including Crypt32. It does not contact a BBS.
