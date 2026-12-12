# ParamEx 2.3.0

**Review thin-film transistor sweeps and contact resistance in one portable Windows executable.** Open a Keysight B1500A EasyEXPERT export, a delimited table or an Excel workbook. Inspect individual samples, adjust a fit and see how the result changes across the cohort. The same C++20 engine runs unattended from the command line.

[User and technical manual](docs/manual.md) · [Extraction contracts](ARCHITECTURE.md) · [Windows x64 releases](https://github.com/TTomGuo/ParamEx/releases)

![ParamEx Studio with a snapped current readout, Transfer fits and cohort statistics](docs/images/transfer.png)

## Start a review

1. Run `ParamEx.exe --portable` on Windows 10 or 11 x64. Drop measurements into Studio. Excel, Python and separate runtime installers are unnecessary.
2. Press **1** for Transfer and Output or **2** for [TLM length and gate-bias fits](docs/images/tlm.png). Check geometry, capacitance and signed bias before interpreting mobility.
3. Hover to inspect a measured point. Drag a boundary or pan the shaded window to preview a fit. Double-click a manual window to restore Auto. **X** toggles device exclusion without deleting data.
4. **Ctrl+C** copies the table and Overall statistics at full precision. **Ctrl+S** saves a session referencing the original files. **Ctrl+E** exports a replayable session, workbook and CSV tables.

Studio starts in the light theme. Press **T** for the [dark theme](docs/images/dark.png). Press **Z** over either plot to focus it and **Esc** to return. Drag the divider above the results to resize the plots, or double-click it to restore the default split.

Open **?** for the offline Technical Guide covering I–V (Transfer & Output) equations, TLM fits, summary statistics, supported files and shortcuts. The [worked example](docs/manual.md#try-a-drain-sweep) includes a small CSV with known results.

## Automate a batch

From Command Prompt, wait for completion and inspect the return code.

```bat
start /wait "" ParamEx.exe --extract "data\run 01" --out "results\run 01"
echo %ERRORLEVEL%
```

**0** means extraction completed cleanly. **2** means a bundle was written with diagnostics, missing or failed fits, or an empty session. **1** means a usage, load or export error. See the [batch contract](docs/manual.md#batch-extraction) for output names and replay.

## Footprint and speed

The Windows x64 release build measured **818,176 bytes**. It imports only Windows inbox libraries and the Universal CRT.

| Local benchmark | Median | p95 |
| --- | ---: | ---: |
| Parse 100 files | 22.81 ms | 23.25 ms |
| Parse and extract 100 files | 49.74 ms | 52.00 ms |
| Interactive event, layout and drawing | 0.675 ms/frame | 0.880 ms/frame |
| Interactive frame including Surface presentation | 0.758 ms/frame | 0.977 ms/frame |

Five paired local `--bench` runs compared 2.3.0 against 2.2.2. Each column reports the median of the five 2.3.0 results for that statistic. Each batch uses 80 EasyEXPERT CSVs and 20 two-sheet XLSX workbooks across all three families, with one warmup and five timed passes. The hidden 1280 × 800 window at 96 DPI receives 100 fit-handle moves and 100 button hover transitions. Timings vary with hardware and load.

## Build and verify

Use an x64 Visual Studio Native Tools prompt with MSVC C++20, the Windows SDK and PowerShell.

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File build\build-cpp.ps1 -RenderPreviews obj\previews
powershell -NoProfile -ExecutionPolicy Bypass -File build\release-version.ps1 -Executable dist\ParamEx.exe
obj\cpp-release\ParamExTests.exe --bench
python tests/import_conditions.py dist/ParamEx.exe obj/import-check
```

The build runs native tests, checks the Explorer icon and audits PE imports. The preview suite renders both themes across 96, 144 and 192 DPI views. Physical input and mixed-monitor behavior require separate desktop checks. The optional `tests/scientific_oracle.py` suite uses `device_processing`, NumPy and openpyxl. To regenerate the guide, put `latex` and `dvisvgm` on PATH or set `TEX_BIN`, then run `python build/generate_guide_latex.py`.

## Installation and existing sessions

A normal launch installs for the current user and registers `.paramex`. Studio verifies the SHA-256 digest before applying a stable update in a writable directory. The batch CLI skips installation and update checks.

Moving from 2.1.5 requires a one-time manual download from [TTomGuo/ParamEx releases](https://github.com/TTomGuo/ParamEx/releases). The older updater checks a different repository. Save and close Studio first. Keep the old executable and back up the session with its inputs and relative paths intact. Verify the new binary’s digest before opening a working copy. ParamEx reads version 2 and 3 sessions and saves version 2.

[MIT License](LICENSE) · [Computer Modern font notices and SIL OFL 1.1](THIRD_PARTY_NOTICES.md)
