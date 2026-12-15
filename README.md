# ParamEx 2.4.2

**Review thin-film transistor sweeps and contact resistance in one portable Windows executable.** Open a Keysight B1500A EasyEXPERT export, a delimited table or an Excel workbook. Inspect individual samples, adjust a fit and see how the result changes across the cohort. The same C++20 engine runs unattended from the command line.

[User and technical manual](docs/manual.md) · [Extraction contracts](ARCHITECTURE.md) · [Windows x64 releases](https://github.com/TTomGuo/ParamEx/releases)

![ParamEx Studio with a snapped current readout, Transfer fits and cohort statistics](docs/images/transfer.png)

## Start a review

1. Run `ParamEx.exe --portable` on Windows 10 or 11 x64. Drop measurements into Studio. Press **Ctrl+F** to focus **Filter FETs…** or **Filter TLM…**. Use **All · Auto · Manual · Flagged** to narrow the list. Excel, Python and separate runtime installers are unnecessary.
2. Mixed lots show **FET** (**1**) for Transfer and Output and **[TLM](docs/images/tlm.png)** (**2**) for length and gate-bias fits. Single-family lots hide the tabs. Check geometry and signed bias before interpreting mobility. Inspector units stay pinned as you type. Enter the areal gate capacitance directly or use the [Cₒₓ calculator](docs/manual.md#geometry-and-dielectric-layers) for a dielectric stack.
3. In Transfer, press **A** for Forward or **B** for Backward. Select **Dual** to overlay the two sweeps. Hover to inspect a measured point. Drag a boundary or pan the shaded window to preview a fit. Double-click a manual window to restore Auto. **X** toggles device exclusion without deleting data.
4. **Ctrl+C** copies the table and Overall statistics at full precision. **Ctrl+S** saves a session referencing the original files. **Ctrl+E** exports a replayable session, workbook and CSV tables. Choose **Export → Replayable session (.paramex)** for a snapshot you can open directly in Studio or pass to `--extract`.

The 44 DIP command bar incorporates the Windows title bar and its window controls. Drag an empty area to move the window. Press **T** to switch between light and [dark](docs/images/dark.png). Installed Studio remembers the choice. Below 1160 DIP, press **]** to open the inspector over the plots. Press **Z** over either plot to focus it and **Esc** to return. Drag the divider above the results to resize the plots, or double-click it to restore the default split.

Press **F1** or **?** for the offline Technical Guide covering FET equations for Transfer and Output, TLM fits, summary statistics, supported files and shortcuts. The Side Peek panel leaves the plots beside it undimmed. Transitions follow Windows animation settings and stop at rest. The [worked example](docs/manual.md#try-a-drain-sweep) includes a small CSV with known results.

## Automate a batch

Run `ParamEx.exe --version` or `ParamEx.exe -V` to print `ParamEx 2.4.2` and exit with code 0 without opening Studio or installing ParamEx.

From Command Prompt, wait for completion and inspect the return code.

```bat
start /wait "" ParamEx.exe --extract "data\run 01" --out "results\run 01"
echo %ERRORLEVEL%
```

**0** means extraction completed cleanly. **2** means a bundle was written with diagnostics, missing or failed fits, or an empty session. **1** means a usage, load or export error. See the [batch contract](docs/manual.md#batch-extraction) for output names and replay.

## Footprint and speed

The Windows x64 Release executable measured **874,496 bytes (854 KiB)**. Its 18 imports are Windows inbox libraries and Universal CRT API sets.

| ParamEx 2.4.0 benchmark | Median | p95 |
| --- | ---: | ---: |
| Parse 100 files | 17.780 ms | 18.227 ms |
| Parse and extract 100 files | 43.950 ms | 45.544 ms |
| Drag a fit handle | 65.200 µs | 211.300 µs |
| Hover over a button | 42.100 µs | 61.500 µs |
| Interactive event, layout and drawing | 52.500 µs/frame | 199.600 µs/frame |
| Interactive frame including Surface presentation | 0.49505 ms/frame | 1.32270 ms/frame |

Each column reports the median of that statistic across five local `--bench` runs. Each batch uses 80 EasyEXPERT CSVs and 20 two-sheet XLSX workbooks covering Transfer, Output and TLM, with one warmup and five timed passes. The hidden 1280 × 800 window at 96 DPI receives 100 fit-handle moves and 100 button hover transitions. Only the final row includes Surface presentation. Timings vary with hardware and load.

The current harness uses one warmup and 20 timed passes per batch. It also measures recomputation, group removal, repeated names, serialization, hover easing and compact Inspector readouts. Each UI replay measures 100 events. Rows labeled “incl. Surface” include presentation. Run from the repository root so the CLI probe can find `dist\ParamEx.exe`. To compare revisions with identical input bytes, pass a directory containing a previously generated 100-file batch after `--bench`. The harness copies that directory into its scratch workspace.

## Build and verify

Use an x64 Visual Studio Native Tools prompt with MSVC C++20, the Windows SDK and PowerShell.

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File build\build-cpp.ps1 -RenderPreviews obj\previews
powershell -NoProfile -ExecutionPolicy Bypass -File build\release-version.ps1 -Executable dist\ParamEx.exe
powershell -NoProfile -ExecutionPolicy Bypass -File tests\version.ps1 dist\ParamEx.exe
obj\cpp-release\ParamExTests.exe --bench
python tests/import_conditions.py dist/ParamEx.exe obj/import-check
```

The build runs native tests, checks the Explorer icon and audits PE imports. The preview suite renders both themes across 96, 144 and 192 DPI views. Physical input and mixed-monitor behavior require separate desktop checks. The optional `tests/scientific_oracle.py` suite uses `device_processing`, NumPy and openpyxl. To regenerate the guide, put `latex` and `dvisvgm` on PATH or set `TEX_BIN`, then run `python build/generate_guide_latex.py`.

## Installation and existing sessions

A normal launch installs for the current user and registers `.paramex`. Studio verifies the SHA-256 digest before applying a stable update in a writable directory. The batch CLI skips installation and update checks.

Moving from 2.1.5 requires a one-time manual download from [TTomGuo/ParamEx releases](https://github.com/TTomGuo/ParamEx/releases). The older updater checks a different repository. Save and close Studio first. Keep the old executable and back up the session with its inputs and relative paths intact. Verify the new binary’s digest before opening a working copy. ParamEx reads version 2 and 3 sessions and saves version 2.

[MIT License](LICENSE) · [Computer Modern font notices and SIL OFL 1.1](THIRD_PARTY_NOTICES.md)
