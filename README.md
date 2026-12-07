# ParamEx

ParamEx is a Windows 10/11 x64 desktop and batch tool for thin-film transistor and contact-resistance measurements. It reads Keysight B1500A EasyEXPERT CSV, CSV/TSV tables and `.xlsx` workbooks (including paired Setup/List sheets). No Excel installation is required.

## Analyze a measurement

Open files or a folder in Studio. Press **1** for **I–V** (one entry per device) or **2** for **TLM** groups. On a device with both sweeps, click **Out** or use the **Transfer | Output** switch above the plots. The table follows the selected view. **Transfer** fits threshold voltage, mobility and subthreshold swing; **Output** fits conductance; **TLM** estimates contact and sheet resistance across channel lengths. Enter areal gate capacitance directly (or supply `Ci`/`Cox` in Transfer metadata). The **C_ox calculator** combines one to four dielectric layers in series. Enter each layer’s relative permittivity and thickness in nm; **Apply C_ox** shares the active stack or manual value across the cohort. Open **?** for input contracts and equations. TLM requires comparable gate and drain conditions; missing geometry can leave mobility blank. Check diagnostics rather than treating missing values as zero.

**Ctrl+S** saves the `.paramex` session. It references the original measurements; it does not embed them. **Ctrl+E** exports the workbook, Results, Summary and Diagnostics CSVs, and a replayable session. For offline batch extraction from Command Prompt:

```bat
start /wait "" ParamEx.exe --extract "data\run 01" --out "results\run 01"
echo %ERRORLEVEL%
```

Exit `0` means clean extraction, `2` means a bundle with diagnostics or failed fits (also used for empty sessions), and `1` means a usage, load or export error.

## Install, update or switch repositories

Studio normally installs for the current user and registers `.paramex` files. Use `--portable` to run in place. Studio checks for newer stable releases over HTTPS and verifies the executable’s SHA-256 before replacing it. The executable’s directory must be writable.

**Moving from 2.1.5 is a one-time manual switch.** The old binary checks the old repository; it cannot discover `TTomGuo/ParamEx`. Before switching, keep the old executable and an untouched backup of the v2 session **and its original inputs**, preserving their paths. Save your work and close the old Studio. Obtain the latest x64 executable from [TTomGuo/ParamEx releases](https://github.com/TTomGuo/ParamEx/releases), compare its SHA-256 to the release notes, then launch it and open a working copy. Do not rely on the old update Restart prompt to save edits: it uses OK/Cancel.

Studio opens version 2 and 3 sessions and saves in version 2 format.

## Build and verify

From an x64 Visual Studio Native Tools prompt with MSVC C++20 and a Windows SDK, run:

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File build\build-cpp.ps1
.\build\release-version.ps1 -Executable dist\ParamEx.exe
```

The build runs the native tests and checks the Explorer icon and Windows inbox DLL imports. Add `-RenderPreviews obj\previews` to render Studio at 96 and 192 DPI. These images do not qualify physical or mixed-DPI input; the 144-DPI fit-handle replay remains unqualified.

For CLI regression tests, run `python tests/import_conditions.py dist/ParamEx.exe obj/import-check` with a fresh output folder. The optional `tests/scientific_oracle.py` checks Transfer, Output and TLM results against `device_processing`, NumPy and openpyxl. See [the architecture](ARCHITECTURE.md) for the data flow and extraction contracts.

ParamEx is licensed under the [MIT License](LICENSE). Display-equation glyph outlines in `src/ui/guide_latex.h` are derived from AMS Computer Modern Type 1 fonts under SIL OFL 1.1; see [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md). To regenerate `src/ui/guide_latex.h`, put `latex` and `dvisvgm` on `PATH` (or set `TEX_BIN`) and run `python build/generate_guide_latex.py`.
