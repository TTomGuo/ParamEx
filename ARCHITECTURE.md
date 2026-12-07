# ParamEx 2.1 Architecture

ParamEx is a portable Windows x64 scientific desktop application and CLI for thin-film transistor (TFT) and contact (TLM) characterization. Written in pure C++20 with Win32, Direct2D, DirectWrite, DirectComposition, and WIC, linking only inbox `ucrt.lib` and Windows OS DLLs.

## Hard Engineering Targets

- **Distribution:** One x64 executable. The build reports its unpacked size and verifies every PE import against the Windows inbox DLL allowlist. Zero `.NET`, zero VC++ Redistributable (`libucrt.lib` replaced by inbox `ucrt.lib`), zero WebView2, zero third-party DLLs.
- **Compile & link discipline:** MSVC `/std:c++20 /O1 /Oi /Os /Ob1 /GL /Gy /Gw /MT /EHsc /GR- /W4 /WX /utf-8 /Zc:throwingNew /Zc:threadSafeInit-` and `/LTCG /OPT:REF /OPT:ICF=10`.
- **Performance:** Cold first-frame paint **< 10 ms**; parsing + full cohort extraction of 100 multi-sweep B1500A files **< 5 ms**; interactive fit-window dragging at **120+ Hz** with zero heap churn on steady frames.
- **Non-destructive transparency:** Invalid files, missing channels, weak fits, and leakage-limited windows stay visible in session state, UI badges, and exported tables with explicit status + diagnostic reason. Nothing is silently dropped.

## One-Way Layer Topology

```mermaid
flowchart TD
    App["src/app (WinMain & CLI entry)"]
    UI["src/ui (3-zone Direct2D Studio: device rail, fit-window review, numeric results)"]
    Platform["src/platform (Win32 Window, D2D/DWrite/DComp Surface, WIC PNG, Workers, Dialogs)"]
    Physics["src/physics (Transfer Lin/Sat + SS + mu(Vg), Output, TLM, House v2 Stats)"]
    IO["src/io (Keysight B1500A EasyEXPERT CSV, TSV/CSV, ZIP+XML .xlsx, .paramex JSON)"]
    Core["src/core (Types, IEEE-754 Numerics/OLS, UTF-8, JSON, RFC 1951 Inflate/ZIP)"]

    App --> UI
    UI --> Platform
    UI --> IO
    Platform --> Core
    IO --> Physics
    Physics --> Core
    IO --> Core
```

`src/core`, `src/io`, and `src/physics` reject Windows headers at compile time. DirectWrite text layout lives in `src/platform`. The guide generator supplies equation geometry because DirectWrite lacks a TeX layout engine.

## Layer Responsibilities

### 1. `src/core` — Zero-Dependency Primitives
- `std::string` owns UTF-8 text and binary buffers. `std::vector` stores ordered samples and `std::map` keeps metadata, ZIP entries and bias groups in key order. Parsers and exporters return diagnostics as values.
- Locale-independent `binary64` parsing and formatting with `std::from_chars` and `std::to_chars`, UTF-8/UTF-16 helpers, compact JSON reader/writer preserving round-trip floats and unknown fields.
- Numerics: ordinary least squares (OLS) with $R^2$ and residual variance, through-origin fit, monotone/acquisition-order branch splitting, log-grid linear interpolation, sample median/IQR, sample SD (`ddof = 1`), and geometric standard deviation (`GSD`).
- Minimal self-contained RFC 1951 raw `DEFLATE` inflater + CRC-32 ZIP directory reader/writer for `.xlsx` ingestion and export. Windows provides no inbox raw DEFLATE ZIP-entry API for this portable layer.

### 2. `src/io` — Instrument Ingestion & `.paramex` Session
- **Keysight B1500A EasyEXPERT CSV (primary lab format):**
  - Recognizes case-insensitive `SetupTitle`, `DataName` and `DataValue` control records in the preamble, ignoring empty padding records. Sweep names retain their case and punctuation; extracts `SetupParameters` / `Measurement.Bias` metadata (fixed $V_\text{DS}$, $V_\text{GS}$ step, integration time, timestamp) before reading `DataName` headers and `DataValue` rows. Supports multi-block / appended sweeps in one file. Direct VDS and VGS declarations are compared separately in canonical volts (exact binary64 equality). Repeats within a preamble or a matching workbook Setup/List pair must agree. A contradiction is diagnosed: only the corresponding measured column may supply that bias, never a channel nominal or session fallback. EasyEXPERT `DataName` blocks inherit settings until redeclared; `SetupTitle` starts a new scope.
  - An exact acquisition control in the first field **anywhere** selects the tagged grammar for the whole delimited source. Setup metadata alone does not: a flat table can have a real preamble. Only `DataName` binds sample positions. A new title or preamble ends the previous block immediately; empty padding and explicit `Comment` rows do not. A rejected or missing header occupies its sweep name but takes no samples. A malformed sample record cannot leave a partial fit eligible. An unrecognized inter-block record with ambiguous scope requires a fresh `SetupTitle`; no typo correction or name inference. Complete measurements after that title still contribute. File prologue records may precede a title, and its preamble may contain instrument metadata. Use a setup wrapper for nonstandard fields between acquisitions. Invalid units retain the identified but unavailable role as described below.
  - A delimited record must tokenize completely and contain valid UTF-8 before it can establish a boundary. At a malformed quote or decoding failure, stop at that record (reported by its starting line); retain already closed blocks but no samples from the still-open block. A flat table has no independent prefix. Clean EOF, including a final record without a newline, uses normal block validation. There is no resynchronization inside unreadable data. A malformed workbook container/XML is not salvageable this way; individual sheet schema diagnostics are available only after the workbook decodes. A saved SHA mismatch rejects the whole source before parsing. A usable prefix can supply results, but a fatal read cannot establish a new whole-file SHA.
  - An omitted title followed by a valid repeated `DataName` is indistinguishable from intentional inheritance. Likewise, data with no acquisition controls can be a genuine flat table. Neither case proves that bytes are unchanged: the saved-source fingerprint check still applies.
- **Delimited text (`.csv`, `.tsv`, `.txt`, `.dat`) & Excel (`.xlsx`):**
  - `.csv` declares comma and `.tsv` declares tab. Auto (`.txt`/`.dat`) decodes **both** grammars from the start, stopping each at its first lexical fault. It retains source spans of quoted fields that contain a competing separator or line break, not copies of their payloads. A field from a fully decoded record supplies counterevidence to acquisition boundaries inside it, not proof that its dialect owns the file. The order of separators and the spelling of a metadata key do not settle this question. Compare the actual acquisition records (title/setup, bound header and samples), not alternate splits of prose. The flat-header limit is 200 records.

    | Evidence in Auto | Decision |
    | --- | --- |
    | One attributed header with finite samples; rival has only prose, an unsupported header or an unrelated lexical error | Use the measured interpretation. |
    | Competing measured interpretations, tied recognizable structures, or a disputed measurement against an independently recognized rival | Reject as ambiguous; request `.csv` or `.tsv`. No delimiter or sample-count vote. |
    | One reading contains only metadata; the other finds samples inside a completely delimited quoted field | Do not import the pasted table. If genuine independent sweeps follow the note in its own dialect, use those; otherwise refuse the contested reading. An independent first sweep cannot vouch for a different sweep inside a complete rival cell. Use an explicit extension if that second sweep was intended. |
    | Recognized structure but no usable measurement | Preserve the actual header/sample diagnostic (for example, a short `DataValue`); don't fall back to punctuation. |
    | Partial suffix | A malformed record supplies no complete fields. Do not publish acquisitions cut from an unterminated cell. If the failed lexer started inside a complete rival cell or borrowed its closing quote, and that rival cell did not itself borrow its origin, use the measured reading only with independent acquisition evidence (not the metadata key). In particular, if **all** headers and samples first appear inside the disputed suffix, request an explicit extension. Compare evidence before a competing fault and return only blocks finalized by the full parse with its line/block diagnostic. A fatal read establishes no new whole-source SHA. |
    | Neither decoder has structural evidence | Return a lexical or missing-header diagnostic; never synthesize a sweep. |
  - Scans up to 200 preamble rows for unambiguous normalized column headers (`normalizeLabel` strips bracketed units `(V)`, `[A]` and squashes separators). A recognized scalar setup tag followed by a magnitude is a declaration, not a header, even if later cells look like columns. Give a numeric column label after such a tag a descriptive name, or use EasyEXPERT `DataName` to mark the header explicitly. Duplicate measurement roles fail with column names rather than guessing.
  - Header inference runs only before data. Date/time/index text can precede the measured columns (including `Timestamp,VG,ID [pA]`); a timestamp value on a setup record stays metadata. Fixed-layout setup records such as `Channel.VName` are never column headers. For a row that could be either, inspect the following preamble: a later header before numeric samples in the proposed measurement positions takes precedence. Use `DataName` for genuinely ambiguous labels; a numeric scalar tag such as `Width` is not inferred as an ancillary column.
  - `.xlsx` reads `xl/workbook.xml`, `xl/sharedStrings.xml`, and `xl/worksheets/sheet*.xml` via a tiny pull-scanner; supports multi-sheet workbooks plus legacy Keithley `List(*)` / `Setup(*)` TLM sheets. Each measurement sheet binds one flat header. Tagged data records in the sheet or its paired setup, or a second table/preamble after its header, reject that measurement, not sibling sheets.
- **Quantity resolution:** Delimited fields and workbook cells reach the same `Setup` and `Columns` rules in `measurement.cpp`. Measurement workbook reads preserve the numeric XML decimal and sparse column positions; report reads produce typed cells. Resolve all bracketed units on each measured header. Equivalent annotations agree; on a conflict or unsupported unit the role remains present, its samples are missing, and the source is diagnosed. For setup, resolve the tag, role, magnitude and separate unit cells together. Both paths shift the lexical decimal by the exact power of ten before binary64 rounding; no measurement tolerance is involved. A genuinely unitless declaration uses V, µm or nF/cm² for its field. Missing, unsupported or contradictory declarations are not defaults. Compare repeats in canonical units, including primary endpoints, W/L and scalar Ci. A conflict stays unresolved for that sweep even if another equal value follows. Matching Setup/List preambles share a scope; other sheets do not. A subsequent EasyEXPERT block inherits each field until it is redeclared. Channel-list nominals are positional and subordinate to a direct hold, not proof of a swept-channel hold. Missing or contradictory mapped holds follow the direct hold's measured-column recovery rule.
- **Geometry and eligibility:** `Workspace::geometryFor` resolves each dimension for the fit: explicit device setting, then source declaration, then lot default **only when absent**. Explicit `Apply W/L` or `Apply C_ox` clears device overrides for that quantity and puts the applied lot value ahead of source metadata. The lot geometry records `appliedWL` and `appliedCi` independently so reopening preserves this distinction. TLM additionally honors an explicit per-file length; a filename cannot repair an invalid recorded length. The physics fit uses the resolved geometry; Results, Summary and Diagnostics use the same analysis records, and reopening reparses fingerprint-checked sources.
- **Numeric result tables:** `tables.cpp` builds Results, Summary and Diagnostics from analysis records. Workbook and CSV exports preserve full-precision numeric cells; Summary has two-row headers, display-unit scaling, and valid/rejected device counts.
- **Session Model (`Cohort -> Substrate -> Device`):**
  - Groups measurements across three families (`Transfer`, `Output`, `TLM`) under physical devices with shared or per-device geometry ($W$, $L$, $C_\text{i}$ source: series dielectric layers $C_\mathrm{i}^{-1}=\sum_i t_i/(\varepsilon_0\varepsilon_{r,i})$, or manual scalar; a device stack replaces the whole cohort stack).
  - Optional geometry fields: `regime` (`Sat` or `Lin`; device overrides cohort, otherwise automatic), and `label` on a dielectric layer. A label without numeric fields is a saved draft, not a capacitor.
  - A device with `excluded: true` retains its source rows and fit status in Results (`Lot status: Excluded`), but contributes neither valid nor rejected devices to Summary/Overall and supplies no length to a TLM group fit.
  - Persists to `.paramex` JSON: relative/resolved source paths, SHA-256 file fingerprints, geometry, cohort/group labels, and **fit-window overrides** (`metric`, `branch`, `xMin`, `xMax`, and an optional legacy `reason`).

### 3. `src/physics` — TFT and Contact Extraction
- **Transfer (`Id`-`Vg`):**
  - Preserves acquisition order; splits double sweeps at turning points into Forward and Reverse branches with acquisition-order direction metadata.
  - **Regime check:** Automatic fits check overdrive at both ends of an on-state window. Missing drain bias defaults to saturation ELR; a user may supply a fallback bias for these sweeps. Invalid recorded bias rejects the threshold fit. When neither strict regime fits at $|V_\text{DS}| > 1\text{ V}$, a saturation fit limited only by excess overdrive is marked `Warn`.
  - **Saturation fit ($\sqrt{|I_\text{D}|} = m V_\text{G} + b$):** Extracts $V_\text{T} = -b/m$, $K$, and $\mu_\text{sat} = 2 m^2 / (C_\text{i} W/L)$, checking half-window slope consistency ($\le 10\%$ kink warning).
  - **Linear fit ($|I_\text{D}|$ vs. $V_\text{G}$):** Extracts $g_{\text{m,max}}$, $\mu_\text{lin} = |g_\text{m}| L / (W C_\text{i} |V_\text{DS}|)$, and linear $V_\text{T}$ extrapolation, restricted to on-state current fraction.
  - **Subthreshold swing:** Searches contiguous step-adaptive windows (`>= 4` points) above the leakage/off floor, from the off-state minimum toward $V_\text{T}$ (or up to 10% of peak current if the threshold is unavailable or leaves too few points). Picks the steepest slope on the first passing (decades, $R^2$) rung: (1, 0.99), (0.5, 0.98), (0.3, 0.90). The last rung is flagged `Warn`.
  - **Companion metrics & curves:** Turn-on voltage $V_\text{on}$, $I_\text{on}$ (branch max positive $|I_\text{D}|$), $I_\text{off}$, $I_\text{on}/I_\text{off}$, double-sweep log-current median hysteresis $\Delta V_\text{T}$, and continuous $\mu(V_\text{G})$ & $g_\text{m}(V_\text{G})$ curves.
  - A forced regime retains its model and warns on an out-of-regime window. Turn-on is unavailable if leakage masks the subthreshold interval or its crossing is past the fitted threshold on the on-state side.
  - **Mobility reliability:** `r_lin` is the zero-to-on secant slope divided by the fitted absolute slope, in percent. `r_sat` uses the squared slope ratio in square-root current space. Both use the measured or linearly interpolated current magnitude at 0 V (never extrapolated); Summary reports mean and sample SD in percent.
  - **Window provenance:** Automatic threshold selection scores linearity plus a small voltage-width preference on the first passing $R^2$ rung. Manual windows fit all measured samples in the interval and retain any legacy review reason. Overrides record the exact chosen bounds and mark `Fit mode` independently of physical warnings. Derived metrics keep the fit status and provenance.
- **Output (`Id`-`Vd` families):**
  - Groups distinct $V_\text{GS}$ steps from B1500A multi-step files or attached device sweeps; checks low-$|V_\text{DS}|$ ohmic linearity (contact crowding indicator) and fits high-$|V_\text{DS}|$ saturation $g_\text{ds}$, $r_\text{o} = 1/|g_\text{ds}|$, Early voltage $V_\text{A}$, and $\lambda$.
- **TLM (`Gated` & `Ohmic`):**
  - Accepts channel lengths $L$ ($\mu\text{m}$) from B1500A parameters, filename tokens (`L50`, `50um`), folder names, or inline table edits; uses leakage-guarded channel current $I_\text{ch} = \min(|I_\text{D}|, |I_\text{S}|)$ when $I_\text{S}$ is available.
  - Computes width-normalized total resistance $R_\text{tot} W(L) = m_W L + 2 R_\text{c} W$: reports $2R_\text{c}$ ($\Omega$), $R_\text{c}/\text{contact}$ ($\Omega$), width-normalized **$R_\text{c} W$** ($\Omega\cdot\text{cm}$), sheet resistance **$R_\text{sh}$** ($\Omega/\square$), transfer length **$L_\text{T}$** ($\mu\text{m}$), $R^2$, and across-$V_\text{G}$ sweep intrinsic contact-corrected mobility **$\mu_0(V_\text{G})$**.
  - A declared drain hold stays fixed when all readbacks fit its bounded noise window, regardless of acquisition order. A programmed drain sweep needs compatible signed endpoints and direction. Without either declaration, a monotone sequence of three distinct drain levels (or an excursion larger than the noise tolerance along one direction) supports a sweep; ambiguous motion and conflicting setup are diagnosed.
  - Each gate retains the signed fixed hold or low-bias sweep endpoints used for its length fit. Within a lot and gate, Studio and exports combine substrates only when the whole population still meets the fit's drain tolerance, including the neighboring gates used for a valid mobility. A read range in `Condition` is the population's observed range; `Mixed VDS` and `Unknown VDS` are not known-bias populations.
- **House Standard v2 Cohort Statistics:**
  - All stored/exported statistics are strictly numeric (never `mean ± std` text strings): `Mean`, sample `SD` (`ddof = 1`), valid `n`, **`CoV (%)`** strictly on ratio-scale metrics ($\mu_\text{sat}, \mu_\text{lin}, \mu_0, SS, K, I_\text{on}, R_\text{c} W, R_\text{sh}$), **`GSD`** ($\exp(\text{SD}(\ln x))$) on log-scale metrics ($I_\text{off}, I_\text{on}/I_\text{off}$), and **`Mean`/`SD` only** (blank spread) on offset/signed metrics ($V_\text{T}, V_\text{on}, \Delta V_\text{T}$).

### 4. `src/platform` & `src/ui` — Modern Direct2D / DirectComposition Studio

- The platform validates UTF-8 paths before constructing native wide `std::filesystem::path` values. Session paths use forward slashes and retain absolute paths across drives or UNC shares.
- Interactive launches install and forward their arguments to `%LOCALAPPDATA%\Programs\ParamEx\ParamEx.exe`, which owns the Start Menu shortcut and per-user `.paramex` association.
  `--portable`, build checkouts and the batch CLI skip installation. If the per-user home is unavailable, Studio opens in place.
- Interactive Studio schedules release checks on a cancellable worker separate from measurement I/O. Inbox WinHTTP fetches bounded HTTPS responses from the ParamEx GitHub release. The updater matches the tag and asset URL, then checks the executable's size, PE prefix and BCrypt SHA-256 against the release digest or the exact entry in `SHA256SUMS.txt`. It flushes a sibling `.new` file, renames the running executable to `.old`, and restores it if the final rename fails. Interactive startup cleans up stale siblings. The CLI and preview renderer never schedule checks.
- **Surface & Palette:** Premultiplied-alpha DirectComposition + Direct2D swap chain (layered fallback when composition is unavailable), per-monitor DPI v2 scaling, precision-instrument palette, zero flicker on resize (`SWP_NOREDRAW` + synchronous commit).
- **Split-Shell Studio Layout:**
  1. **Left Device Rail & Parameters Inspector:** Collapsible TLM group/device list, Output companion tags, status pills (`Auto`, `Warn`, `Corrupt`), empty-state drop target, and device/global geometry ($W, L, C_{\mathrm{ox}}$ with direct entry or a dielectric stack calculator).
  2. **Center Canvas (I–V and TLM datasets, three analysis views):**
     - **I–V · Transfer:** Review forward/reverse transfer fits.
     - **I–V · Output:** Select a gate bias to review drain sweeps and ohmic/saturation fits.
     - **TLM:** Inspect width-normalized resistance against length or compare contact parameters across gate biases.
  3. **Bottom Summary Drawer:** Scrollable device/sweep metric table with a pinned House Standard v2 summary for the active lot, condition and branch/gate, with per-metric populations. Plots and summary columns follow the selected result. Axis titles rotate the same scripted DirectWrite runs as horizontal labels; table order and display units do not change stored or exported metrics.
- **Keyboard-First Controls:** `J`/`K` or `Up`/`Down` step devices, `1`/`2` switch datasets, `F`/`B` switch sweep branch, `Ctrl+O` open files/session, `Ctrl+Shift+O` open folder, `Ctrl+S` save `.paramex`, `Ctrl+E` export bundle.
- **Technical Guide:** `?` opens the active analysis view. The pinned header switches between **I–V** and **TLM**; the pinned **Transfer | Output** switch appears only on I–V. Guide navigation is independent of the workspace: `1` selects I–V Transfer, `2` selects TLM, and Left / Right cycle Transfer, Output, and TLM.
- **Headless CLI & Test/Preview Modes:**
  - `ParamEx.exe --extract <input...> --out <dir>` writes the same numeric workbook, CSV tables and session as Studio's Export Bundle.
  - `ParamExTests.exe --render-previews <dir>` renders deterministic 96 and 192 DPI Studio snapshots covering Transfer, Output, TLM, compact layouts, and all Technical Guide LaTeX pages.
