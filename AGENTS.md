# ColorFacet Project Guidelines

## Stopping / Restarting foobar2000
- You may close `foobar2000`, overwrite `foo_colorfacet.dll` in `%APPDATA%\foobar2000-v2\user-components-x64\foo_colorfacet\foo_colorfacet.dll`, and relaunch `foobar2000.exe` at any time during development and testing without asking first.
- Prefer exiting cleanly first (`CloseMainWindow()` or `foobar2000.exe /exit` with a short wait so it saves its config), and if it does not exit promptly, force-closing (`Stop-Process -Name foobar2000 -Force`) is permitted so dev/test loops are not blocked.
