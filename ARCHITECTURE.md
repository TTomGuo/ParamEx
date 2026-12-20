# ParamEx 2.5.3 architecture

Studio and the command line share one C++20 extraction engine. A session stores the settings needed to repeat a review against the original files. The analysis records supply both the plots and the numeric reports. The [manual](docs/manual.md#extraction-equations) defines the equations, units and quality gates. The [Studio specification](UI_DESIGN.md) defines the interaction and layout.

## Layer dependencies

An arrow permits a direct project include. [The source check](build/check-source.ps1) enforces these edges. The table writer is a separate node within `src/io` because it consumes physics results. The remaining I/O code reads measurements and sessions without depending on the solver.

```mermaid
flowchart TD
    App["src/app · entry and Win32 host"] --> UI["src/ui · Workspace and Studio"]
    App --> Platform["src/platform · Windows adapters"]
    App --> Core["src/core · types, numerics, UTF, JSON and ZIP"]
    UI --> Platform
    UI --> Tables["src/io/tables.cpp · report assembly"]
    UI --> IO["src/io · measurements, workbooks and sessions"]
    UI --> Core
    Tables --> Physics["src/physics · fitting and statistics"]
    Tables --> IO
    Physics --> IO
    Physics --> Core
    IO --> Core
    Platform --> Core
```

- `src/app/main.cpp` resolves `--version` and `-V` before any installation or window creation. Both print `ParamEx 2.5.3`. The remaining paths enter `runStudio` or `extract`.
- `src/ui/workspace.cpp` owns the session and derived results. Studio owns window-local selection, focus, animation, hover and drag state. Batch extraction uses the workspace without constructing Studio.
- `src/platform` implements file access, hashing, graphics, native pickers, window placement, registration and updates. The portable build wraps every core, I/O and physics translation unit with a trailing [Windows header check](src/core/portable_check.h).
- The application and native tests link the same shared objects. Tests may inspect all layers. Application code cannot include test helpers.

## From acquisition to pixels and files

```mermaid
flowchart TD
    Inputs["CSV, TSV, text or XLSX"] --> Decode["readMeasurement"]
    Session["Session JSON"] --> Resolve["Resolve paths and check SHA-256"]
    Resolve --> Decode
    Decode --> Sweeps["Sweeps, geometry and signed bias"]
    Sweeps --> Fit["Transfer, Output and TLM fits"]
    Fit --> Results["Metrics, curves and diagnostics"]
    Results --> Scene["Studio layout and hit targets"]
    Scene --> Draw["Direct2D and DirectWrite"]
    Draw --> Display["DirectComposition or WIC"]
    Results --> Tables["Results, Summary and Diagnostics"]
    Tables --> Stage["Stage CSV, XLSX and session"]
    Stage --> Publish["Promote bundle or restore previous files"]
    Scene --> Review["Commit fit bounds"]
    Review --> Fit
```

Measurements stay in acquisition order. Missing samples remain gaps. The importer carries source and sweep identity into each fit, so repeated titles, repeated gate voltages and multiple cycles can stay distinct. A reviewed range is scoped to the source, sweep, metric and branch. Its bounds use the horizontal axis units of the fit.

If a saved review names a missing sweep in a readable source, `Workspace::recompute` records a `SourceWarning` for that input. Studio shows the source filename in the navigator notice. `resultTables` writes the warning to Diagnostics with the source identity and blank family, sweep and condition. The measurements, fit status and statistics stay unchanged.

## Ingestion contracts

**Delimited records.** `.csv` selects comma and `.tsv` selects tab. `.txt` and `.dat` try both grammars. Each decoder records the source spans of quoted fields containing competing separators or line breaks. A punctuation count cannot identify the intended measurement. The first 200 records bound the search for a flat header.

| Evidence in automatic detection | Decision |
| --- | --- |
| A bound header and finite samples in one grammar, only prose or an unrelated error in the other | Use the measured interpretation. |
| Competing measurements or a tie between recognizable structures | Reject as ambiguous and request an explicit extension. |
| Apparent samples inside a completely decoded rival quoted field | Exclude the pasted table. Independent acquisitions outside that field can still contribute. |
| Identifiable structure without usable samples | Preserve the structural diagnostic, including a short sample record. |
| Malformed suffix | Stop at the first lexical fault. Require independent evidence for acquisitions disputed by the other decoder. |
| Neither grammar identifies a header | Report the lexical fault or missing header. |

**EasyEXPERT.** An exact acquisition control in the first field selects the tagged grammar for the whole source. `SetupTitle` begins a new metadata scope. `DataName` binds the positions of subsequent `DataValue` records. Repeated headers inherit setup until a field is redeclared. A rejected header reserves its sweep name. A malformed sample invalidates its block. After a record with ambiguous scope, another title must establish the next acquisition. Empty padding and explicit comments do not close a block.

A decoding or quoting fault retains only completed blocks and reports the starting line of the bad record. There is no independently usable prefix in a single flat table. A fatal read cannot establish a new whole-file fingerprint. A saved digest mismatch rejects the source before analysis.

**Flat tables and workbooks.** A timestamp, date or index may precede the measured columns. Scalar setup tags followed by magnitudes and channel declarations stay in the preamble. Duplicate roles are ambiguous. A later header before numeric samples in the proposed columns takes precedence. Use `DataName` when labels would otherwise be ambiguous.

The workbook reader resolves ZIP entries, shared strings and sparse cells. Numeric XML decimals reach the same unit conversion as delimited fields. A Keithley List sheet and its matching Setup sheet share a metadata scope. Each measurement sheet binds one flat header. Tagged acquisition rows or a second table reject that measurement. Independent siblings can survive a sheet schema error. A corrupt ZIP container or unreadable workbook XML prevents workbook decoding.

**Units and bias.** The parser shifts the decimal exponent before rounding to binary64. Equivalent normalized declarations must agree exactly. A recognized role with an unsupported or conflicting unit retains its position and missing samples. Direct drain and gate bias declarations are separate. A conflict requires the corresponding measured column. A channel nominal or user fallback cannot resolve it. A declared hold tolerates bounded readback noise. A declared sweep must agree with signed endpoints and direction. The [input rules](docs/manual.md#what-the-importer-trusts) describe the user-visible diagnostics.

## Analysis and session identity

`src/io/session.cpp` reads and writes a numeric format version of 2. The hierarchy is cohort → substrate → device → source files and fit overrides. Within a device, the record for a review includes `source`, `sweep`, `metric`, `branch`, `xMin` and `xMax`. The metric identifies the fitted quantity. A threshold window stays attached to that measurement when the regime changes. The source path can be relative to the session. Paths spanning drives or shares remain absolute.

`geometryFor` resolves explicit device geometry, recorded values and defaults. A default can fill an absent dimension. It cannot repair a contradictory one. Applying dimensions or capacitance across a cohort explicitly changes precedence for that quantity. The independent `appliedWL` and `appliedCi` settings survive a round trip. A device stack replaces the cohort stack as a unit. TLM also honors individual source lengths.

| Family | Boundary the solver preserves |
| --- | --- |
| Transfer | Split at turning points in acquisition order. Pair Forward and Backward within a cycle. Use the selected regime and geometry for both drag previews and committed fits. Report unavailable mobility when normalization is missing. |
| Output | Group by gate step and signed drain branch. Keep low-field ohmic and high-field tangent intervals distinct. |
| TLM | Compare the whole population at a gate, including signed holds or sweep endpoints. A comparable neighboring gate is required for a mobility derivative. Excluded devices supply no length to the group fit. |

`Workspace::recompute` rebuilds derived results from the sources and current settings. `Workspace::setExcluded` retains the device, source results and fit provenance while omitting that device from summary populations. Report cells are numeric. The measured value, fit mode, status and reason stay separate. Decimal output tries 15 significant digits and uses 17 when required for a round trip. The [statistics contract](docs/manual.md#exclusion-and-cohort-statistics) distinguishes signed, ratio and logarithmic quantities.

## Document and publication lifetime

```mermaid
stateDiagram-v2
    [*] --> Clean
    Clean --> Dirty : Edit a setting or import data
    Dirty --> Clean : Restore saved settings
    Dirty --> Saving : Save
    Saving --> Clean : Publish and record fingerprint
    Saving --> Dirty : Write or promotion failed
    Dirty --> Prompt : Close, clear or replace
    Prompt --> Dirty : Cancel or dismiss
    Prompt --> Proceed : Discard
    Prompt --> Saving : Save before proceeding
    Clean --> Proceed : Continue pending action
    Proceed --> Clean : Clear or open validated document
    Proceed --> [*] : Close
```

This diagram follows a saved document. A pending action continues after a successful save. Canceling the picker or failing a write preserves the edits. Exporting a snapshot leaves the active document and its saved fingerprint alone.

The UI thread owns the active workspace and the pending `Job`. It makes the source read-only while the worker reads it. A load builds a candidate workspace. The message pump waits on the job and update thread handles alongside input and the frame timer. Thread exit publishes the result even when the window queue is full. The UI adopts a result or marks a session saved only after that wait. A rejected replacement leaves the active workspace intact.

`Workspace::save` and `Workspace::bundle` use [same-volume staging](src/ui/publish.cpp). Under a publication lock, ParamEx flushes staged files, checks protected paths and backs up displaced destinations. If a promotion fails, it reverses earlier promotions. Failed rollback retains the staging path in the diagnostic for recovery. This protects against reported I/O failures. A multi-file rename sequence offers no single power-loss transaction.

The CLI writes `results.xlsx`, `Results.csv`, `Summary.csv`, `Diagnostics.csv` and `session.paramex`. Exit 2 indicates a published bundle with missing or failed results, source warnings, analysis diagnostics or an empty session. Exit 1 indicates a command, load or publication failure. A warning on an individual metric can accompany exit 0.

## Window and rendering ownership

Win32 delivers client pixels. The host converts pointer and client dimensions to device-independent pixels (DIP) using the monitor DPI. `Studio::Impl::build` constructs marks, hit targets, traces and review bands in one coordinate space. The caption hit test, cursor lookup, input dispatch and painting refresh that same layout when dirty. The header keeps a separate list of control footprints so disabled and static controls remain client space. `Studio::Impl::instrumentStrip` reserves 34 DIP before laying out eligible plots.

The [branch picker](src/ui/studio_picker.cpp) uses the ordered branch index so Output sweeps with the same gate voltage and opposite drain signs stay distinct. `Studio::Impl::selectGate` handles direct choices, steps, keyboard and wheel input, plot legend and table clicks, and the nearest measured gate from a TLM edit. Only the list highlight changes before keyboard confirmation. Transfer comparisons use distinct included devices with finite drain-current samples. A different sweep from a checked device reuses that device’s slot. Leaving Transfer clears the overlay and its checks.

The [Win32 host](src/app/desktop.cpp) samples an owned pointer position before layout and reuses it for the cursor after editor placement. A client drag keeps its own coordinates and capture, separate from caption buttons and Windows move or size loops. Ordinary held clicks update hover but retain their original command identity. `Studio::Impl::accepts` filters covered hits during panel transitions. The inspector clips targets before applying feedback. Each layout validates the native editor against a visible field. A missing or clipped target cancels the draft and destroys the child window.

`Studio::Impl::chart` keeps a projected plot frame and the index of the source curve. Snapping compares screen distances and reads the corresponding finite sample. A drag owns capture and a draft interval. Release commits through `Workspace::review`. Escape cancels. A manual reset applies to the selected fit and branch. A change to the workspace or layout invalidates the scene. Hover can refresh retained control marks without rebuilding the plots.

DirectWrite measures the same text and weights used for drawing. Direct2D draws through `Surface::paint` for display and `writePreviewPng` for a WIC bitmap. The screen path uses DirectComposition. Offscreen previews specify the DPI and dimensions explicitly and snap animation to its settled state. The [design specification](UI_DESIGN.md#windows-and-explorer) explains monitor, dialog and native menu ownership.

## Deployment boundaries

An interactive launch can install under `%LOCALAPPDATA%\Programs\ParamEx` and register the per-user session association and shortcut. A checkout build, `--portable` and the extraction CLI skip installation. If the per-user home is unavailable, Studio opens in place.

A separate cancellable worker checks release metadata over WinHTTP. It selects the versioned Windows x64 executable for the tag, checks the asset URL when using API metadata and requires a SHA-256 digest from that metadata or the exact `SHA256SUMS.txt` entry. It validates the payload before replacing the executable. A failed final rename attempts to restore the previous file. The CLI and preview renderer never schedule an update.

## Why not X?

### Why not make Excel part of the import path?

Lab and batch machines can have different Office installations. The [workbook reader](src/io/workbook.cpp) and [ZIP implementation](src/core/zip.cpp) keep measurement cells and units on the same path as delimited data. The cost is an explicit subset of workbook structures. ParamEx does not evaluate spreadsheet formulas.

### Why not store rendered results in the session?

A plot cannot establish which signed hold, source bytes or interval produced a fit. Source fingerprints and scoped decisions let Studio and the CLI recompute the same review. This choice requires archiving the original inputs with the session.

### Why not use a separate screenshot renderer?

A second layout engine would let the gallery diverge from native text metrics, control positions and plot bounds. WIC reuses Studio painting without requiring a visible window. Real focus, capture, non-client hit tests and Explorer dialogs still need Windows desktop replays.

### Why not import another theme library?

The release is one Windows x64 executable with a budget of 18 inbox DLL imports. The menu path probes optional UxTheme functions at runtime on supported systems. Explorer owns picker geometry. Unsupported systems keep their native behavior.

## Verification

[The build](build/build-cpp.ps1) compiles with MSVC C++20, `/W4 /WX` and link-time optimization. It verifies the PE version, both CLI version flags, Windows imports and Explorer icon. [CI](.github/workflows/ci.yml) also checks formatting, Clang diagnostics, documentation references and preview pixels.

From the checkout root with the C++ toolchain and uv installed, run

```powershell
./build/check-source.ps1 -Clang
./build/build-cpp.ps1 -RenderPreviews obj/previews
uv run --no-project --python 3.12 --with pillow==11.3.0 python build/check-docs.py obj/previews
```

Run the native groups with each sanitizer in a separate object directory. Neither command replaces the release executable. Use the x64 MSVC 14.44 desktop toolchain with the AddressSanitizer component, including the runtime DLL on the executable search path and the CRT support libraries on the linker search path. ASan uses `/Zi` and `/DEBUG:FULL`. The UBSan build uses Clang 19.1.7 from the pinned Zig package in trap mode.

```powershell
./build/build-cpp.ps1 -Sanitizer ASan
./build/build-cpp.ps1 -Sanitizer UBSan
```

[The resilience group](tests/resilience.cpp) mutates text, workbook, session and placement inputs from seed `0x250`. It tests path-conversion faults, locks each output in turn and checks the saved bytes after rollback. [Pointer tests](tests/studio_pointer.cpp) exercise 0, 1, 3 and 101 branches at 96, 120, 144 and 192 DPI, along with comparison, fit bounds and panel transitions. Private-desktop suites exercise capture, document replacement, recent sessions, source menus and Explorer pickers. The [cursor replay](tests/pointer_desktop.py) checks actual cursor handles, `WM_NCHITTEST`, capture ownership and editor dismissal on a private input queue. The optional [scientific oracle](tests/scientific_oracle.py) uses NumPy, openpyxl and the device-processing package.

The [benchmark harness](tests/bench.cpp) accepts `obj\cpp-release\ParamExTests.exe --bench` from the repository root after the build. It warms each batch once, measures 20 passes and replays drag and hover events in a hidden window. Rows marked “incl. Surface” include the presentation call. These timings do not measure physical display latency. Pass a fixed 100-file input directory after `--bench` to reuse the same bytes.

The [guide generator](build/generate_guide_latex.py) converts Computer Modern equations to `src/ui/guide_latex.h`. Regeneration requires LaTeX, dvisvgm and clang-format. The compiled program uses the checked-in outlines.
