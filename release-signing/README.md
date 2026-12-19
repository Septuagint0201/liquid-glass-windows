# Release signing

From 0.3.0, each release's `SHA256SUMS` is signed with the release key, an SSH key (Ed25519) that signs nothing
else. `allowed_signers` holds its public half under the name `liquid-glass-release`, for the `file` namespace.

Fingerprint: `SHA256:T9deMUVASMffSA76grIGBY8qooC2LTJK5att5aKXM8I`

To check a download, put `allowed_signers` beside `SHA256SUMS` and `SHA256SUMS.sig`, then in PowerShell:

    cmd /c "ssh-keygen -Y verify -f allowed_signers -I liquid-glass-release -n file -s SHA256SUMS.sig < SHA256SUMS"

It prints `Good "file" signature for liquid-glass-release` when `SHA256SUMS` is the one the key signed. Then compare
the zip's SHA-256 (`(Get-FileHash <zip>).Hash`) with its line in `SHA256SUMS`.

A new key would be announced in a release signed with this one.
