# ColorFacet (`foo_colorfacet`) & Artwork Downloader (`foo_colorfacet_art`)

A modern **64-bit foobar2000 v2** Default UI library browser inspired by classic `foo_facets` and `ReFacets` — featuring hardware-accelerated Direct2D **Album Art thumbnail views**, inline cover stacks, instant type-to-filter, and an independently installable **Artwork Downloader** component.

This repository builds **two independent 64-bit components** that can be installed separately or together:
- **`foo_colorfacet.dll` (ColorFacet)** — Multi-pane media library viewer with Direct2D album art views, grouping/stacks, and instant filtering.
- **`foo_colorfacet_art.dll` (ColorFacet Artwork Downloader)** — Standalone parallel album cover & artist picture downloader that works anywhere in foobar2000 (with or without ColorFacet) and automatically integrates with ColorFacet when both are installed.

## Features

### ColorFacet (`foo_colorfacet`)
- **Multi-Pane Cascading Facets:** 1–8 horizontally split panes with draggable dividers, multi-value tag splitting (`%<genre>%`, `%<artist>%`, `%<album artist>%`), custom titleformat columns, and an `"All (N)"` summary item (auto-hidden when only 1 item matches).
- **Album Art Display Modes (per pane):**
  - **Text (List)** with optional right-aligned track count & duration statistics
  - **Album Art (Bottom Labels)** with 2×2 cover collage on the `"All"` tile and font-aware selection card padding
  - **Album Art (Right Labels)**
  - **Album Art (No Labels)** with hover caption bar
- **Flexible Thumbnail Sizing:**
  - **Adaptive Fill (Vary Size to Fit Columns):** Targets a chosen size preset (`Small` – `Huge` or `Ctrl + Mouse Wheel` zoom) and smoothly scales thumbnails up or down to maximize column use as the window resizes
  - **Auto-fit 2 / 3 / 4 / 5 per Row:** Fixed column count scaled to panel width
  - **Fixed pixel presets (`64 px` – `256 px`)** and smooth **Ctrl + Mouse Wheel** zoom
- **Pane Grouping & Inline Cover Stacks:**
  - Group any pane by titleformat (e.g. Album Artist, Decade, Year, Genre, First Letter, Folder) using **Collapsible Sections** or **Inline-Unfold Cover Stacks**.
  - `Space` unfolds/collapses stacks, single-open accordion behavior, visual-row keyboard navigation, and automatic stack expansion when filtering narrows to a single stack.
- **Instant Type-to-Filter & Keyboard Navigation:**
  - Start typing in any pane to filter immediately using foobar2000 query syntax.
  - **`F3`** jumps to the filter bar without clearing the current query (also configurable in **Preferences → Keyboard Shortcuts → `[main] → Library → ColorFacet: Focus Filter Bar`**).
  - **`Esc`** collapses open stacks or clears the filter; **`Down Arrow`** moves from the filter bar into the active pane; **`Tab` / `Shift+Tab`** switches focus between facet panes.
  - Multi-select (Click / Ctrl / Shift / Ctrl+A), 4-way grid navigation, OLE drag-and-drop directly to playlists, separate `ColorFacet Selection` & `ColorFacet Playback` playlists, native foobar2000 context menus, and `ui_selection_holder` support.
- **Sorting:** Name, Track Count, Duration, Year, or **Path** (natural hierarchical folder order), ascending or descending.
- **Preferences (Native Dark Mode):**
  - **Preferences → Media Library → ColorFacet** — editable columns, double-click / middle-click actions, playlist interaction
  - **Preferences → Media Library → ColorFacet → Search** — Enter key behavior (play immediately vs. focus pane first)

### ColorFacet Artwork Downloader (`foo_colorfacet_art`)
- **Works Standalone or with ColorFacet:** Install on its own in any foobar2000 v2 x64 setup, or alongside `foo_colorfacet.dll` for automatic missing-art downloads, live thumbnail cache injection, and an in-panel progress status bar.
- **Parallel Multi-Source Downloads:**
  - **Album covers:** iTunes, Deezer, MusicBrainz / Cover Art Archive
  - **Artist pictures:** Deezer, TheAudioDB
- **Smart Auto-Save & Manual Review:**
  - Configurable **certainty threshold (50–100%)** for auto-saving to music folders (`folder.jpg` / `artist.jpg`, parent-folder artist saving, overwrite rules).
  - Optional **Manual Match Picker** window for reviewing candidates below the certainty threshold.
- **UI Entry Points:**
  - **Track Context Menu:** Right-click any tracks in a playlist or library viewer → **Artwork Downloader → Download Missing Album Art / Download Missing Artist Art**
  - **Library Window:** **Library → ColorFacet Artwork Downloader** for full-library scans, live log, and cancellation
  - **Preferences:** **Preferences → Tools → ColorFacet Artwork Downloader**

## Installation

### Option 1: Component Packages (Recommended)
1. Download `foo_colorfacet-<version>-x64.fb2k-component` and/or `foo_colorfacet_art-<version>-x64.fb2k-component` from [Releases](https://github.com/astralhash/ColorFacet/releases).
2. In foobar2000 (x64), open **File → Preferences → Components**, click **Install...** (or drag and drop the `.fb2k-component` file(s) into the window).
3. Click **Apply** and restart foobar2000.

### Option 2: Manual DLL Install
Copy the desired DLL(s) to:
```text
%APPDATA%\foobar2000-v2\user-components-x64\foo_colorfacet\foo_colorfacet.dll
%APPDATA%\foobar2000-v2\user-components-x64\foo_colorfacet_art\foo_colorfacet_art.dll
```
Restart foobar2000, then open ColorFacet via **Library → ColorFacet** or embed it in your Default UI layout (**View → Layout → Enable layout editing mode → Replace/Add UI Element → Media Library Viewers → ColorFacet**).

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

The compiled 64-bit components will be at:
- `build/foo_colorfacet.dll`
- `build/foo_colorfacet_art.dll`

## License

MIT — see [LICENSE](LICENSE).
