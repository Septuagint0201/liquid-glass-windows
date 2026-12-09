# Security policy

Liquid Glass changes how Windows draws its own shell. It connects to Explorer, Start, Search and the shell
experience hosts through Windows' XAML diagnostics interface, and its optional DWM part runs code inside the
Desktop Window Manager. A fault there can take down the taskbar or, for DWM, the desktop until Windows restarts it.
[DISCLOSURE.md](DISCLOSURE.md) describes exactly what runs where.

## Reporting a vulnerability

Please report security problems privately, through GitHub's private vulnerability reporting: open the repository's
**Security** tab and choose **Report a vulnerability**. Do not open a public issue for a security problem.

Useful in a report:
- the Windows version and build (`winver`), and which parts were running (taskbar, shell glass, DWM);
- what an attacker would need (a local account, a crafted file, another process) and what they would gain;
- steps to reproduce, and the logs under `%LOCALAPPDATA%\LiquidGlass` if they matter. Check them for personal
  details before attaching them.

You will get an answer as soon as the report has been read. Fixes are released as new builds; the report stays
private until a fix is out.

## Scope

In scope: privilege boundaries the project creates or relies on, such as the elevated sign-in task and its install
folder, the data folders' permissions, the control channel between the session host and Explorer, the DWM
launcher's checks, and anything that would let another program use the project's connections or code inside
Explorer or DWM.

Out of scope: crashes or visual faults without a security effect (open a normal issue), and problems in Windows
itself.

## Supported versions

Only the newest preview build is supported.
