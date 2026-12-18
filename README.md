# ParamEx 2.5.2

Inspect thin-film transistor sweeps and extract contact resistance from a single Windows x64 executable.

![Light Studio showing paired Transfer plots, the readout strip and fit inspector](docs/images/transfer.png)

![Dark Studio showing the same Transfer sweep and lot statistics](docs/images/dark.png)

[User manual](docs/manual.md) · [Output](docs/images/output.png) · [TLM](docs/images/tlm.png) · [Welcome](docs/images/welcome.png) · [Changes](CHANGELOG.md)

## Review a lot

1. Run `ParamEx.exe --portable` on Windows 10 or 11. Drop a measurement folder, a file or a `.paramex` session into Studio. ParamEx reads Keysight B1500A EasyEXPERT data, CSV, TSV, text and XLSX, including Keithley List and Setup sheets.
2. Check the signed bias in the header and the device dimensions and gate capacitance in the inspector. In a mixed lot, press **1** for Transfer and Output or **2** for transmission line method (TLM) fits. On Transfer, **A** and **B** switch direction, **Dual** overlays the pair and **C** compares up to six included Transfer devices when at least two have measured traces.
3. In Output or a TLM group, use **‹** and **›** to step through measured branches. Click the gate voltage to choose from the list. A single branch shows just its value.
4. Hover to read a sample. Click an editable limit for exact entry. Drag a fit edge or move a shaded interval within the measured range to preview the result. Release to commit, press **Esc** to cancel or double-click a manual interval to restore Auto. **X** excludes the device from statistics while preserving its measurements.
5. Press **Ctrl+S** to save a session or **Ctrl+E** to export the workbook, CSV tables and session together. **Keep the original measurements.** Sessions reference them by path and SHA-256 fingerprint.

**T** switches themes, **]** toggles the inspector and **F1** opens the offline guide. Outside a build checkout, a normal interactive launch installs for the current user and registers `.paramex`. Portable mode and batch extraction skip installation. Excel, Python and a separate runtime installer are unnecessary to run ParamEx.

## Try an extraction

Save the [worked drain sweep](docs/manual.md#try-a-drain-sweep) as `output.csv` beside `ParamEx.exe`. In Command Prompt, run

```bat
start /wait "" ParamEx.exe --extract output.csv --out report
echo %ERRORLEVEL%
```

Check `report\Results.csv` for a low-field conductance of 20 µS and a high-field conductance of 1 µS (about 1,000 nS in the CSV). Exit **0** means the bundle completed without failed metrics, source warnings or analysis diagnostics. **2** means the bundle needs review, including an empty session. **1** means a usage, load or export error. See the [batch contract](docs/manual.md#batch-extraction).

Both `--version` and `-V` print `ParamEx 2.5.2` without opening a window.

## Build from source

From an x64 Visual Studio Native Tools prompt with C++20, the Windows SDK and PowerShell, run

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File build\build-cpp.ps1 -RenderPreviews obj\previews
```

The build runs the native tests, renders previews, verifies both version flags, checks the 256-pixel Explorer icon and audits the Windows DLL imports. It writes `dist\ParamEx.exe`. The [architecture](ARCHITECTURE.md) covers extraction, verification and benchmark scope. The [Studio design](UI_DESIGN.md) documents layout, color and window behavior.

[MIT license](LICENSE) · [Computer Modern notices and SIL OFL 1.1](THIRD_PARTY_NOTICES.md)
