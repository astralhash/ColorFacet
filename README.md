# ColorFacet (`foo_colorfacet`)

A modern **64-bit foobar2000 v2** Default UI component inspired by classic `foo_facets` and `ReFacets` — bringing back **Album Art thumbnail views** with hardware-accelerated Direct2D rendering, dark mode support, and a built-in parallel artwork downloader.

## Features

- **Multi-Pane Cascading Facets:** 1–8 horizontally split panes with draggable dividers, multi-value tag splitting (`%<genre>%`, `%<artist>%`, `%<album artist>%`), custom titleformat columns, `"All (N)"` summary row (auto-hidden when only 1 item matches), and a real-time search/filter bar supporting foobar2000 query syntax.
- **Album Art Display Modes (per pane):**
  - **Text (List)** with optional track count & duration statistics
  - **Album Art (Bottom Labels)** with 2×2 cover collage on the `"All"` tile
  - **Album Art (Right Labels)**
  - **Album Art (No Labels)** with hover caption bar
- **Flexible Thumbnail Sizing:**
  - **Auto-fit 2 / 3 / 4 / 5 per Row** (automatically scales covers to the maximum size for the panel width)
  - Fixed pixel presets (`64 px` – `256 px`) and smooth **Ctrl + Mouse Wheel** zoom
- **Sorting:** Name, Track Count, Duration, Year, or **Path** (natural hierarchical folder order), ascending or descending.
- **Full Keyboard & Mouse Integration:** Multi-select (Click / Ctrl / Shift / Ctrl+A), arrow-key navigation in lists and 4-way navigation in grids, type-ahead jump, double-click/middle-click actions, native foobar2000 context menus, and `ui_selection_holder` support.
- **Built-in Parallel Artwork Downloader:**
  - Downloads missing **album covers** (iTunes, Deezer, MusicBrainz / Cover Art Archive) and **artist pictures** (Deezer, TheAudioDB).
  - Configurable **certainty threshold (50–100%)** for auto-saving to music folders (`folder.jpg` / `artist.jpg`, parent-folder artist saving, titleformat filenames).
  - Optional **Manual Match Picker** window for low-certainty candidates.
  - In-panel download progress status bar and a dedicated **Library → ColorFacet Artwork Downloader** window with live log and cancellation.
- **Preferences:**
  - **Preferences → Media Library → ColorFacet** (editable columns, double-click / middle-click actions, playlist interaction)
  - **Preferences → Media Library → ColorFacet → Artwork Downloader** (sources, auto-download, certainty threshold, filename & folder rules)

## Installation

1. Build `foo_colorfacet.dll` (or grab a release build).
2. Copy `foo_colorfacet.dll` to:
   ```
   %APPDATA%\foobar2000-v2\user-components-x64\foo_colorfacet\foo_colorfacet.dll
   ```
3. Restart foobar2000.
4. Open via **Library → ColorFacet**, or embed it in your Default UI layout (**View → Layout → Enable layout editing mode → Replace/Add UI Element → Media Library Viewers → ColorFacet**).

## Building from Source (Windows x64)

Requirements:
- Visual Studio 2022 / Build Tools (MSVC C++20, Windows 10/11 SDK)
- CMake 3.25+ and Ninja
- [foobar2000 SDK](https://www.foobar2000.org/SDK) extracted into `sdk/`

```powershell
# From a VS 2022 x64 Developer Command Prompt (or after calling vcvars64.bat):
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_MSVC_DEBUG_INFORMATION_FORMAT=Embedded
cmake --build build -j 8
```

The compiled 64-bit component will be at `build/foo_colorfacet.dll`.

## License

MIT — see [LICENSE](LICENSE).
