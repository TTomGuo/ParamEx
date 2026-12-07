# ParamEx 2.1 — Modern Split-Shell Studio Stellar UI/UX Specification

This specification governs `src/ui/`, `src/platform/`, and `resources/`. The portable engine (`src/core`, `src/io`, `src/physics`) also serves the headless CLI (`--extract`). Studio ships as a single executable and uses Windows inbox graphics libraries.

---

## 1. Core UX & Visual Principles (Linear / Figma / macOS-Grade Studio Stellar)

1. **Edge-to-Edge Hairline Split Shell (Zero Floating-Card Soup):**
   - Replace thick `#CDDEE5` outer gutters and floating drop-shadowed cards with an architectural **edge-to-edge split shell**:
     - **`48 DIP` Top Bar** (`#000F30` `studio-navy`)
     - **`256 DIP` Left Sidebar** (`#F3F7F9`, i.e. `studio-mist` `#CDDEE5` at 26% over `#FFFFFF`, separated from the main workspace by a single `1 DIP` `#DDE7EC` hairline)
     - **Pure `#FFFFFF` Main Workspace** (divided horizontally into `44 DIP` Context Bar + Plot Stage + Seamless Data Table + Pinned Summary Footer by crisp `1 DIP` `#DDE7EC` / `#EBF1F4` hairlines).
2. **Two dataset tabs (`I–V | TLM`):**
   - Press `1` for I–V or `2` for TLM. Counts show distinct I–V devices and aggregate TLM groups.
   - A device row opens Transfer (Output for an Output-only device); its `Out` tag opens Output. On paired devices a `Transfer | Output` control precedes the branch or gate selector. Plots and table always switch together.
   - Active segment is a crisp `#FFFFFF` pill (`5.5 DIP` radius) with `#000F30` Semibold `12 px` text; inactive segments are transparent with `white @ alpha 184` text.
3. **Zero "Cohort" Jargon Anywhere in the UI:**
   - Never display the word `"Cohort"` in any UI label, table or footer.
   - Use **`I–V`** or **`TLM`** in the sidebar, **`W/L → All`** and **`C_ox → All`** in Parameters, and **`Overall (n = X)`** for the active population in the pinned table footer.
4. **Typography — Proportional `Segoe UI` (`tnum`) + Scientific Superscripts:**
   - Enable OpenType **`DWRITE_FONT_FEATURE_TAG_TABULAR_FIGURES`** (`'tnum'`) on `Segoe UI` (`Regular` & `Semibold`) everywhere — zero `Consolas` slashed terminal zeros.
   - Format wide-range UI numbers (`|v| >= 1e5` or `0 < |v| < 1e-3`) in clean scientific notation with real superscripts (**`7.77 × 10`<sup>`8`</sup>**, **`2.49 × 10`<sup>`−7`</sup>**, Unicode minus `−` `\xE2\x88\x92`), while keeping CSV/XLSX exports at full IEEE-754 precision.
   - Format `R²` to 4 fixed decimals (`R² 0.9998`; show `R² >0.9999` from 0.99995 upwards), and clamp sub-`1e-12 * |mean|` floating-point roundoff SDs to `0` in UI display.
   - Render real subscripts/superscripts on every quantity and unit (`V`<sub>`TH`</sub>, `V`<sub>`on`</sub>, `µ`<sub>`sat`</sub>, `µ`<sub>`lin`</sub>, `I`<sub>`on`</sub>`/I`<sub>`off`</sub>, `ΔV`<sub>`TH`</sub>, `C`<sub>`ox`</sub>, `R`<sub>`c`</sub>`·W`, `R`<sub>`sh`</sub>, `L`<sub>`T`</sub>, `µ`<sub>`0`</sub>, `cm²/V·s`, `V`<sup>`−1`</sup>).

---

## 2. Studio color tokens

| Token / Derived Mix | Hex / RGBA | Role |
| --- | --- | --- |
| `studio-navy` | `#000F30` | `48 DIP` top bar fill; primary body/table/title ink (`18.6:1` on `#FFFFFF`) |
| `studio-blue-deep` | `#001163` | Pressed primary button; muted Reverse sweep overlay (`alpha 80` in `Both` mode, full `#001163` in `Reverse` mode) |
| `studio-blue-shade` | `#0023A4` | Hover primary button fill; hovered secondary button text and open disclosure text; header range chip text |
| `studio-blue` | `#003CFF` | Top-bar `Export` CTA button; active device `3 DIP` left accent bar; primary measured curve; fit-window boundary lines (`1.4 DIP`) & vertical pill trim handles (`5×28 DIP`, `2.5 DIP` radius) |
| Active input | `#003CFF` on `#FFFFFF` | `1.5 DIP` focus ring around the native editor |
| `studio-blue-pale` | `#B0CBFF` | Fit-window translucent wash (`alpha 56` over `#FFFFFF`); selected table row fill (`alpha 56` over `#FFFFFF`) |
| `studio-mist` | `#CDDEE5` | Sidebar wash (`#F3F7F9`), `1 DIP` structural hairlines (`#DDE7EC`), soft row dividers (`#EBF1F4`), table header/footer tint (`#F7FAFB`), light segmented track (`#EDF2F5`) |
| `studio-crimson` | `#A51E56` | **Dashed linear fit tangent line (`1.6 DIP`) + `V`<sub>`TH`</sub> intercept dot** on white plots so the fit line stands out crisply against the `#003CFF` data curve! |
| `gray` (`#6E7785` / `#888888`) | `#737C8C` | Dashed gate-leakage `|I`<sub>`G`</sub>`|` trace; muted labels use `#000F30 @ alpha 148` (`> 5:1` contrast) |
| **OK / Auto** | Dot `#3C7C71` · Pill `#B7D1CB` / `#002E28` | `studio-teal` dot, pale fill and deep text |
| **Manual** | Pill `#EDF2F5` / `#0023A4` | Quiet fit-window provenance; does not replace a warning |
| **Warn** | Dot `#F6C663` · Pill `#EFDBB6` / `#654900` | `studio-amber` dot, pale fill and deep text |
| **Error** | Dot `#A51E56` · Pill `#F8B5C6` / `#680031` | `studio-crimson` dot, pale fill and deep text |
| **Stepped Output / TLM Cycle** | `#003CFF`, `#0023A4`, `#144F47`, `#A51E56`, `#5B59B3`, `#654900` | Contrast-verified Studio shade/deep cycle (`>= 4.5:1` on white) |

---

## 3. Exact Zone-by-Zone Layout (`1280×800` Reference, Responsive `1024×680` to `4K`)

Single-line controls center the measured DirectWrite line height. Adjacent labels and values share a typographic baseline, including scripted units. The text scale is 10/11/12/13 DIP plus 14 DIP brand text; pill/control/card radii are 4/6/8 DIP.

All standalone clickable actions use bordered or filled Studio Stellar buttons; there are no floating pure-text action buttons. Light secondary buttons use white fill, a `1 DIP` `#DDE7EC` border, a `6 DIP` radius and centered navy Semibold text (`11 DIP` compact, `12 DIP` body). Hover switches to pale blue fill and shade ink. Destructive `Clear` uses `#F8B5C6` fill and `#680031` border and text on hover. Disabled light buttons use `#F4F8FA` fill, `#E6EEF2` border and navy text at alpha 92. Primary buttons use cobalt fill and white text. Menu entries, segmented tracks, data rows/cells, icon controls and the dashed drop well keep their own interaction styles.

### A. Top Bar (`48 DIP` height, `#000F30`)
- **Left (`14 DIP` pad):** `28×28 DIP` TFT Gate & Channel tile: a white gate beside a cyan active channel on slate `#1E293B` (`6 DIP` radius, `1 DIP` `white @ alpha 36` border) + **`ParamEx`** (`14 px` Semibold `#FFFFFF`) + subtle session pill (`Untitled` in white at alpha 120 before loading; `Unsaved` or the filename thereafter, with `*` for edits). The pill hugs the centered label with `8 DIP` padding on each side. Middle-elide the name only when needed to keep `16 DIP` clear before the centered track.
- **Center:** Two-segment pill **`[ I–V | TLM ]`** (`84×26 DIP` segments with mode names and muted counts on a shared measured baseline).
- **Right (`14 DIP` pad):**
  - **Save ▾** offers **Save** (`Ctrl+S`) and **Save As…** (`Ctrl+Shift+S`). **Save** writes the current `.paramex` in place after the first save. Save remains available for an empty named session; Export requires results. An empty session still shows the drop well.
  - Primary **`Export`** button with white down-chevron (`28 DIP` height, `6 DIP` radius, `#003CFF` fill, `#FFFFFF` Semibold) opening a clean dropdown menu: **`Export Bundle`** · **`Export Workbook (.xlsx)`** · **`Export Results (.csv)`**. While the menu is open, Escape closes it and workspace navigation and scrolling pause. The bundle includes the workbook, Results/Summary/Diagnostics CSVs and `session.paramex`.
  - The **`?`** guide button (`24×24 DIP`) follows Export. Its header shows the running version and lets the user check for updates or restart into an installed release. Dismiss the guide with its close target, `Esc`, or the backdrop.
  - After WinHTTP downloads a release and BCrypt verifies its SHA-256, a DirectWrite-measured **Restart · vX.Y.Z** button appears immediately left of Save. Header controls retain `6 DIP` gutters and a `14 DIP` right margin. Restart is user-initiated and prompts when the workspace contains unsaved work.

### B. Left Sidebar (`256 DIP` at `1280` width, scales `240..300 DIP`; `#F3F7F9` fill, `1 DIP` `#DDE7EC` right border)
1. **Top — `Devices` List (flex height):**
   - Header (`12 DIP` pad): `I–V · N` or `TLM · M` (`12 px` Semibold muted) on left. `Open ▾` offers **Open files or session…** (`Ctrl+O`) and **Open folder…** (`Ctrl+Shift+O`) beside `Clear` on right (`60×26 DIP` and `46×26 DIP` compact buttons with a `6 DIP` gap). These are counts of distinct devices (including rejected I–V devices) or aggregate TLM results, not successfully loaded files.
   - **Single-line `31 DIP` device rows on a `34 DIP` pitch** (`8 DIP` horizontal inset, `8 DIP` radius):
     - Active row: `#FFFFFF` fill + `1 DIP` `#DDE7EC` border + `3×20 DIP` `#003CFF` left accent bar + Semibold title.
     - Left of row: `7 DIP` semantic status dot and middle-elided device or group name.
     - The bordered `Out` companion tag sits beside the device name. The right slot holds the QA pill (`Warn`, `Rejected`, `Excluded`), followed by a reserved `20×20 DIP` remove slot. Dots, titles, chevrons, `18 DIP` tags and pills, and the remove control share the row centerline. Hover reveals a vector `×` without replacing the row label or badges. One click removes the device, member source (all its sweeps), or group from the session only; files on disk are unchanged. Right-click shows the full identity in a native menu, with Explorer reveal and path copy for existing files, and, when editable, **Exclude from Overall** / **Include in Overall** above removal. Exclusion dims the device in the sidebar and drawer without hiding its curves or measurements. A blue outline and tinted fill identify the selected companion. The TLM row selects the group and refreshes its diagnostic. Its chevron independently folds the members.
   - With results, explicit notices and warnings sit below a hairline at the bottom of the rail. Unreadable files show their diagnostic in the stage only, without an editable fallback drain bias.
2. **Bottom — Docked `Parameters` Property Grid (`1 DIP` `#DDE7EC` top border, `#FFFFFF @ alpha 115` dock background):**
   - Header: `Parameters` on the left, with at least `6 DIP` clearance to the `64×24 DIP` Apply buttons, spaced `6 DIP` apart. `W/L → All` broadcasts the current device dimensions in Transfer/Output; `C_ox → All` broadcasts the current normalization independently in each analysis view. Both replace prior overrides for that quantity across devices in the active cohort; subsequent device edits remain local. Explicit per-source TLM lengths remain local to their source.
   - **Flush `#FFFFFF` bordered property grid (`6 DIP` radius throughout Parameters, `8 DIP` inner padding, `1 DIP` `#DDE7EC` outer border, `1 DIP` `#EBF1F4` internal cell dividers, `32 DIP` row height):**
     - *In `Transfer` & `Output`:*
       - Row 1 (2 equal cells): `W` left / right-aligned `200 µm` · `L` left / right-aligned `20 µm` (click any cell to edit inline!).
       - A click anywhere in a parameter cell opens a borderless, right-aligned native `EDIT` in its value region. The field label stays visible. Studio draws a white fill and blue focus ring with a `6 DIP` radius (`4 DIP` inside a range chip). The desktop centers 12 DIP Segoe UI Semibold by its pixel metrics. Enter/Tab commit and retain focus for invalid input; Escape cancels. Leaving an unset cell blank (including ASCII whitespace) is a clean no-op. Clicks, right-clicks outside the editor, drops and window Close accept valid input or discard invalid drafts, then proceed. Right-clicking inside the editor uses the native Edit menu.
       - Row 2 shows editable areal capacitance in nF/cm². In Transfer, a bordered control cycles Auto → Sat → Lin → Auto; shade ink identifies a forced regime.
       - A 28 DIP row shows the condition or companion field on the left and **C<sub>ox</sub> calculator** flush right. The disclosure opens a framed grid 4 DIP below, with one 32 DIP row per layer: optional UTF-8 label (defaults to L1, L2, …) | ε<sub>r</sub> | t (nm). Clearing a label does not change a layer’s electrical properties. A full-width 24 DIP **+ Add layer** button sits 6 DIP below the grid and grows it up to four rows; × removes a row when there is more than one. Complete dielectric layers combine in series. Blank rows do not affect capacitance; a half-filled layer cannot produce a stack value. C<sub>ox</sub> → All broadcasts the complete stack or manual value. The dock ends 12 DIP below its last row.
     - *In `TLM`:*
       - Row 1 (2 equal cells): `V`<sub>`GS`</sub> left / `< 1 V >` step selector or inline edit · `W` left / `200 µm`. A raw member shows editable `L (µm)` in the first cell. An ungated aggregate displays a static `Ohmic` label.
       - Row 2 (2 equal cells): `C`<sub>`ox`</sub> left / `38.36 nF/cm²` · `Fallback V`<sub>`DS`</sub> left / `0.1 V` (live update, no reload!).

### C. Main Workspace (`#FFFFFF` pure canvas)

#### Empty workspace and file drops

With no results the left rail collapses to zero width, the Parameters dock and results drawer have zero height, and the calculator resets closed. The full-width workspace centers a dashed `8 DIP` rounded card with a vector folder, **Drop files or folders**, the hint **CSV · XLSX · TXT · .paramex — auto-routed to I–V & TLM** and one-click **Open files…** and **Open folder…** buttons. Other clicks inside the card open the Open menu below the pointer. `Ctrl+O` and `Ctrl+Shift+O` open the corresponding pickers directly.

Up to five **Recent sessions** appear below in `30 DIP` rows. Clicking a row opens the session; hovering reveals a bordered `20×20 DIP` × in its reserved right slot, with muted ink that switches to navy on a selected-fill background under the pointer. Clicking × removes just the Recent entry. Successful opens and saves move the path to the front of the UTF-8 path array in `%LOCALAPPDATA%\ParamEx\recent.json`. Missing paths are pruned at startup; clicking a session moved or deleted mid-run removes it immediately and displays **Removed missing session from Recent: _filename_**. Portable Studio keeps recents in memory only. Empty-workspace notices appear on a centered muted status strip below the welcome and Recent block.

Drop any mix of files and folders anywhere in the window. An empty workspace highlights the welcome card and shows **Drop to open**. With results, a translucent navy wash (`0x28000F30`) covers the entire workspace below the top bar, including the rail and Parameters dock. The cobalt outline (`8 DIP` corner radius) is inset `8 DIP` from all edges, clear of the footer text and right scrollbar. A centered white `260×56 DIP` card shows **Drop files or folders to add** above **Drop .paramex to open session**. The save prompt refuses drops.

#### I–V: Transfer view
1. **`44 DIP` Context Bar (`1 DIP` `#EBF1F4` bottom hairline, `18 DIP` horizontal pad):**
   - Left: Light segmented pill (`#EDF2F5` track, `#FFFFFF` active pill) **`[ Forward | Reverse | Both ]`** beside a `28 DIP` **`Pair N ›`** button when there are multiple pairs, followed by the **eye-level active-device KPI strip** (`V`<sub>`TH`</sub>, `µ`<sub>`sat`</sub> or `µ`<sub>`lin`</sub>, `SS`, `I`<sub>`on`</sub>`/I`<sub>`off`</sub>, `ΔV`<sub>`TH`</sub>).
   - Fit windows apply on handle release or endpoint entry. A single-branch sweep shows only its Forward segment, without an empty track. Each overridden plot has a `24 DIP` compact `Reset` button in its header; manual provenance stays in the table. No reason editor interrupts dragging.
2. **Dual Scientific Plot Stage (`~54%` height, `18 DIP` gap, `1 DIP` `#DDE7EC` bottom hairline):**
   - **Zero slider clutter below the plots!** Each plot has:
     - **`26 DIP` Plot Header:** Bold `13 px` title + inline line-swatch legend on left (`Threshold & Mobility` with `#003CFF` `|I`<sub>`D`</sub>`|`<sup>`1/2`</sup> or linear `|I`<sub>`D`</sub>`|` with green `g`<sub>`m`</sub> & `#A51E56` `Fit`; `Subthreshold & Leakage` with `#003CFF` `|I`<sub>`D`</sub>`|` & measured `#737C8C` `|I`<sub>`G`</sub>`|` when available), and a **clickable Range + R² chip** (`#F4F8FA` fill, `1 DIP` `#DDE7EC` border, `6 DIP` radius: **`−10.0 → −3.25 V | R² 0.9998`** — click left or right bound in the chip to type exact numbers!). Keep the Transfer title, legend, bounds and optional Reset on one row; when space is tight, place R² on a narrow row below. Primary axis titles read bottom-to-top in a 16 DIP strip outside the tick labels; secondary titles read top-to-bottom. The saturation threshold axis uses `|I`<sub>`D`</sub>`|`<sup>`1/2`</sup>` (µA`<sup>`1/2`</sup>`)`. No horizontal unit row is needed.
     - **Crisp `#FFFFFF` Plot Box (`1 DIP` `#DDE7EC` frame, `#EEF3F6` gridlines, `1–2–5` ticks with Unicode `−`):**
       - `studio-blue-pale` (`#B0CBFF @ alpha 56`) shaded fit window, `1.4 DIP` `#003CFF` vertical window guides, and **centered `5×28 DIP` rounded `#003CFF` vertical pill trim handles** for direct pointer dragging!
       - `#003CFF` (`2.0 DIP`) active curve (plus subtle `#001163 @ alpha 72` opposite-branch curve when `Both` is selected), and **`#A51E56` (`1.6 DIP` dashed) fit tangent line** (with intercept dot on `V`<sub>`TH`</sub>)!
3. **Seamless Data Grid + Pinned Summary Footer (remaining height):**
   - Edge-to-edge header bar (`31 DIP`, `#F7FAFB` fill, `1 DIP` `#DDE7EC` bottom border): `Device`, mobility (cm²/V·s), reliability (%), `V`<sub>`TH`</sub>` (V)`, `V`<sub>`on`</sub>` (V)`, `SS (mV/dec)`, `I`<sub>`on`</sub>`/I`<sub>`off`</sub>, `ΔV`<sub>`TH`</sub>` (V)`, `Status`.
   - Scrollable `32 DIP` rows (`1 DIP` `#EBF1F4` row hairlines, `#B0CBFF @ alpha 56` active-row fill, `2.5 DIP` `#CDDEE5` right scroll thumb when needed). Status column shows concise status pills (`Auto`, `SS leakage-limited`, `Corrupt workbook`). Show `Manual` for a manual fit on the displayed branch, alongside any warning rather than in place of it.
   - **Pinned `40 DIP` footer (`#F6F9FB` fill, `1 DIP` `#DDE7EC` top border):** Leave the strip blank without a selection. `Overall (n = X)` counts contributing devices/groups at the active condition and branch or gate. Excluded devices do not contribute. Show muted `n=X` under a column when its valid sample count is nonzero and smaller than Overall. A 4 DIP slate scrollbar indicates additional rows. Append `, Y rej.` for comparable devices with no accepted metric; an unmeasured branch is not rejected. Align each bold mean and muted spread with its column, inline when they fit or stacked when narrow. Omit spread for a single observation. Use House Standard v2 spread (`−0.480 ± 0.012` (matched decimal places) for `V`<sub>`TH`</sub>/`V`<sub>`on`</sub>/`ΔV`<sub>`TH`</sub>; `0.558 ± 16.2%` CoV for `µ`/`SS`; reliability as mean ± SD in percentage points; `3.98 × 10`<sup>`8`</sup>` ×/÷ 1.62` GSD for `I`<sub>`on`</sub>`/I`<sub>`off`</sub>)!

#### I–V: Output view
- **Context Bar:** Gate step selector pill (`All steps` or individual `V`<sub>`GS`</sub> step for window editing) + active-step KPI strip (`g`<sub>`ds`</sub>, `r`<sub>`o`</sub>, `V`<sub>`A`</sub>, `g`<sub>`ohmic`</sub>, `R`<sub>`on`</sub>) . Clicking a gate legend selects its series. A manual window has a header `Reset` beside the range chip.
- **Plot Stage:** Wide `I`<sub>`D`</sub>` (µA)` vs. `V`<sub>`DS`</sub>` (V)` stepped family plot using the 6-color Studio cycle, `#B0CBFF` saturation window with `#003CFF` pill trim handles, `#A51E56` dashed fit line, and header range chip (`−9.0 → −6.5 V | R² 0.9952`).
- **Seamless Data Grid + Summary Footer:** `Device`, `V`<sub>`GS`</sub>` (V)`, `R`<sub>`on`</sub>` (kΩ)`, `g`<sub>`ohmic`</sub>` (µS)`, `r`<sub>`o`</sub>` (MΩ)`, `g`<sub>`ds`</sub>` (µS)`, `V`<sub>`A`</sub>` (V)`, `λ (V`<sup>`−1`</sup>`)`, `Status`.

#### TLM workspace
- **Context Bar:** `[ Selected V`<sub>`GS`</sub>` | V`<sub>`GS`</sub>` Sweep ]` view pill + interactive `V`<sub>`GS`</sub> scrub track (`V`<sub>`GS`</sub>` = 1 V`) + KPI strip (`R`<sub>`c`</sub>`·W`, `R`<sub>`sh`</sub>, `2R`<sub>`c`</sub>, `L`<sub>`T`</sub>, `µ`<sub>`0`</sub>) . The length plot shows a header `Reset` for a saved override at the selected gate.
- **Dual Plot Stage:** Left: `R`<sub>`tot`</sub>`·W (Ω·cm)` vs. `L (µm)` points (`#003CFF`) + `#A51E56` dashed OLS line + header `R²` chip; Right: Gate-bias sweep `R`<sub>`c`</sub>`·W` (`#003CFF`) & `µ`<sub>`0`</sub> (`#144F47`) vs. `V`<sub>`GS`</sub>` (V)`.
- **Seamless Data Grid + Summary Footer:** `Group`, `V`<sub>`GS`</sub>` (V)`, `R`<sub>`c`</sub>`·W (Ω·cm)`, `R`<sub>`sh`</sub>` (Ω/sq)`, `L`<sub>`T`</sub>` (µm)`, `µ`<sub>`0`</sub>` (cm²/V·s)`, `R`<sub>`c`</sub>` (Ω)`, `2R`<sub>`c`</sub>` (Ω)`, `Status`.

---

### D. Technical Guide

The `?` opens a centered white card up to `880×576 DIP` over a translucent navy backdrop (`#000F30` at alpha 115). Allow `32 DIP` at each side and `28 DIP` above and below the card. The header contains the title, a centered `148 DIP` **I–V | TLM** switch, a `28 DIP` bordered update button with `18 DIP` of horizontal padding, and a `28×28 DIP` vector close control with a hover frame. The update button stays visibly disabled while checking. Below the `54 DIP` divider, I–V shows a left-aligned **Transfer | Output** switch matching Studio’s context bar; TLM hides it. The initial page matches the active analysis view. Guide navigation does not change the workspace selection: `1` selects I–V Transfer, `2` selects TLM, and Left / Right cycle Transfer, Output, and TLM.

Inside the `24 DIP` margins, the `264 DIP` input column pairs format, column, bias, geometry and review requirements with their values. A `20 DIP` gutter separates it from the equation cards. Transfer covers saturation and linear thresholds and mobility, subthreshold swing, hysteresis, and gate capacitance from relative permittivity and thickness. Output covers low-field conductance and the high-field fit used for resistance and Early voltage. TLM covers the width-normalized length fit and contact-free mobility across gate biases.

Each equation card has a pale `#F4F8FB` fill, a hairline border and a physical interpretation. LaTeX sets the display equations in Computer Modern. Direct2D draws their checked-in glyph outlines and rules at native resolution. All Transfer cards fit in the default modal without scrolling. Short viewports scroll only the body; the header, I–V sub-switch, and shortcut strip stay fixed.

### E. Save confirmation

Before clearing, closing, replacing or restarting a session with unsaved changes, Studio draws **Save changes?** above the workspace (and above the Technical Guide when it is open). The full-client navy scrim uses `#000F30` at alpha 115. The centered white card is up to `400×152 DIP`, with an `8 DIP` corner radius and `24 DIP` padding. Its footer aligns **Cancel**, **Discard** and **Save** to the right in `30 DIP` tall buttons with `8 DIP` gaps. Cancel is neutral, Discard uses destructive-tinted text, and Save is cobalt with white semibold text.

Enter saves and proceeds only if saving succeeds. Discard proceeds without saving. Escape, Cancel and a click on the scrim all leave the session unchanged. While the card is open, shortcuts, scrolling, context menus, file drops and repeated Close requests cannot act on the workspace.

### F. Layout and scientific readouts

Measure text at its rendered size, including scripts. An unset fallback drain bias displays a dash. The Transfer KPI strip places Choi mobility reliability (`r_sat` or `r_lin`, %) immediately after mobility. The log plot names both drain and gate current when both are present; a small slate ring marks resolved turn-on. The SS tangent extends at most 1.5 decades beyond each end of its fit window. The hysteresis readout follows the active forward/reverse pair. A drawer row identifies manual provenance for the displayed sweep and distinguishes a missing file or changed source from an unreadable workbook.

## 4. Required 192 DPI Offscreen Previews (`-RenderPreviews`)

`ParamExTests.exe --render-previews <dir>` MUST render these four 192-DPI (`2560×1600 px`) Studio previews:
1. `stellar-transfer.png` — `Transfer` mode (matching the approved Split-Shell design: single-line device rows, docked 2×2 `Parameters` grid, KPI context bar, dual plots with `#003CFF` pill trim handles + `#A51E56` dashed fit lines + header range chips, scientific `× 10⁸` table, and pinned summary footer).
2. `stellar-output.png` — `Output` mode (stepped `I`<sub>`D`</sub>`–V`<sub>`DS`</sub> family + `Output` table).
3. `stellar-tlm.png` — `TLM` mode (dual `R`<sub>`tot`</sub>`·W(L)` + `R`<sub>`c`</sub>`·W(V`<sub>`GS`</sub>`)` plots + `TLM` table).
4. `stellar-guide.png` — `?` Technical Guide modal open over `Transfer` mode.

The same command renders the I–V Output and TLM guide pages as `stellar-guide-output.png` and `stellar-guide-tlm.png`. The `stellar-compact-*` counterparts use a 1024×680 DIP viewport at 96 DPI. `stellar-compact-welcome.png` shows the full-width onboarding, a hovered Recent ×, and a status notice. `stellar-compact-drag-over.png` shows the full-workspace wash, inset outline, centered two-line card, and footer clearance. `stellar-compact-cox-calc.png` shows a Transfer device with the calculator expanded. `stellar-compact-save-prompt.png` shows the save confirmation over a dirty Transfer workspace.
