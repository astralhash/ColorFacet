# ColorFacet Project Guidelines

## Stopping / Restarting foobar2000
- **Never force-kill** the `foobar2000` process (`Stop-Process -Force`, `taskkill /F`, etc.) when deploying or restarting `foo_colorfacet.dll`.
- Always exit foobar2000 **cleanly** so it saves its configuration and layout state:
  - Prefer `foobar2000.exe /exit` (or `Get-Process foobar2000 | ForEach-Object { $_.CloseMainWindow() }`), then wait for the process to terminate before copying the DLL and relaunching.
