# ParamEx 2.3.0 Studio design

This specification governs `src/ui/`, `src/platform/`, and `resources/`. The portable engine (`src/core`, `src/io`, `src/physics`) also serves the headless CLI (`--extract`). Studio ships as a single executable and uses Windows inbox graphics libraries.

## Studio Layout

The minimum client is 1024 × 680 device-independent pixels (DIP). The left column contains document and dataset controls. The stage shows one selected record, with its cohort below. Keep acquisition, extraction, display rounding and export precision independent. Changing theme, plot focus or the split never changes a saved review.

### Light and Dark Themes

Studio starts in the light theme. Use **T** or the moon or sun in the sidebar to switch themes. The choice belongs to the current Studio window. Editors and modal controls own their keyboard input. The Direct2D display list uses the active palette at build time, while sidebar controls always use dark ink roles.

| Role | Light | Dark |
| --- | --- | --- |
| Command sidebar | #000F30 | #00091F |
| Canvas | #F5F8FB | #000F30 |
| Elevated plot, readout and table surfaces | #FFFFFF | #08193D |
| Structural hairline | #DDE7EC | #162C5B |
| Primary and muted text | #000F30 and 69% navy | #FFFFFF and #CDDEE5 |
| Measured trace and boundaries | #003CFF | #5288FF |
| Fit and threshold intercept | #A51E56 | #F47DA9 |
| Fit wash | 22% #B0CBFF | 13% #B0CBFF |
| Accepted ink on fill | #002E28 on #B7D1CB | #9BE5D4 on #002E28 |
| Warning ink on fill | #654900 on #EFDBB6 | #F8E7B9 on #654900 |
| Rejected ink on fill | #680031 on #F8B5C6 | #DF83A7 on #680031 |

Use at least 4.5∶1 contrast for text and 3∶1 for data marks. Use tabular figures, proper signs, superscripts, subscripts and explicit units. State labels, dashed fits, a ring at turn-on and a strike through excluded names supplement color. Primary actions keep white ink on #003CFF in both themes.

## Launchpad

The brand panel occupies 38% of the window, clamped to 300–420 DIP. It contains the TFT mark, product title, release number and keyboard shortcuts. A named session with no records retains its session name, dataset selector and Save menu. The Parameters dock and drawer disappear and the calculator closes.

The right panel centers a dashed drop card. **Open files…** and **Open folder…** launch their pickers immediately. Clicking the rest of the card opens the two-choice menu. Up to five recent sessions appear in 42 DIP rows with separate filename and folder columns. The hover × removes only the recent entry. Studio prunes stale paths, displays a notice under the list and keeps portable-mode recents in memory.

Dropping measurements appends them. Dropping a session requests replacement. A full-client wash and inset outline indicate an active drop over a populated workspace. The save prompt blocks drops.

## Command sidebar

The full-height column measures 264 DIP at 1280 DIP width and scales from 244 to 300 DIP. Its 52 DIP header holds the 28 DIP TFT mark, product and session names, theme control and **?**. A star indicates unsaved changes. The dataset selector shows I–V device and TLM group counts above **Open** and **Clear**.

- I–V devices use a 44 DIP pitch. TLM groups and members use 40 DIP. The first line carries state, a middle-elided name, optional **Out** companion and a reserved remove slot. The second shows mobility and threshold, conductance and Early voltage, contact resistance times width and length count, or the individual length.
- A 3 DIP blue bar marks the selected card. The group chevron changes expansion independently of selection. Right-click for full identity, source location, inclusion and removal. Removing a record leaves its measurement file intact.
- The diagnostic callout sits above Parameters. Wheel events inside a long notice scroll its wrapped lines independently of the device list. A rejected source can still show a reason in the main stage.

### Parameters and gate capacitance

The recessed property grid uses #001163, 1 DIP dividers, 32 DIP rows and right-aligned semibold values. Click anywhere in a cell to edit the value. The borderless Windows editor uses the grid or plot surface color and a blue focus ring. Enter and Tab commit, Escape cancels. Invalid explicit commits retain focus. Clicking outside commits valid text or discards an invalid draft.

**W/L → All** applies dimensions across the current cohort. **Cₒₓ → All** applies normalization independently. Individual edits remain local. A Transfer device cycles through Auto, Sat and Lin. The calculator supports up to four dielectric layers with optional labels, relative permittivity and thickness in nm. Complete layers combine in series. Blank rows have no effect and partial layers cannot supply capacitance. TLM exposes gate voltage or individual length, width, capacitance and fallback drain bias.

## Measurement stage

A 46 DIP ribbon shows the active name, condition and relevant dataset controls. Long names share the space with a second-line bias label. Exclude or Include, Save, Export and an available restart action align to the right.

The 58 DIP readout tiles have 8 DIP gaps, 6 DIP corners and a 2 DIP accent above mobility, output conductance or width-normalized contact resistance. Each tile aligns the value and unit on a shared baseline. The top line carries a metric name and available quality or review information. An unavailable value appears as a dash.

| Analysis | Selection | Plots |
| --- | --- | --- |
| Transfer | Forward, Reverse, Both and the active pair | Threshold and mobility alongside subthreshold swing and leakage |
| Output | Gate button, legend or table row | Drain sweeps and the active high-field tangent |
| TLM | Selected gate or sweep, slider and group members | Length regression and gate-bias sweep, or a raw source |

Plot cards use 12 DIP side margins, reinforced left and bottom axes and 2.2 DIP measured curves. The compact Transfer layout moves the full range chip and Reset together to a second line. The threshold dot and turn-on ring carry voltage tags. The swing tangent extends up to 1.5 decades beyond each fit endpoint.

- **Z** focuses the plot under the pointer, defaulting to the first plot. Each dual-plot header also has a focus control. Use the same control, **Z** or **Esc** to return.
- Hover snaps to the nearest measured sample in screen space. Drag a handle to change one endpoint or move the shaded band to pan. The live card shows four significant figures and fit quality. Release commits and Escape discards the draft. Click a bound for exact entry. Double-click inside a manual window or use Reset to restore Auto.
- Drag the centered 32 × 3 DIP grip to resize plots against results. The split is limited to 32–74% of the space below the readouts. Double-click the divider to restore 54%.

### Results

The 31 DIP header and 46 DIP Overall footer stay pinned around the scrolling 32 DIP rows. A hover tint follows the pointer. **X** excludes or restores the selected device. Exclusion strikes only the displayed name and removes that device from aggregate statistics and TLM fits. **Copy** or **Ctrl+C** copies all rows and the summary at full precision in drawer units. Successful copy displays **Copied TSV** for 1.6 seconds.

Overall anchors a two-line 46 DIP footer: bold means sit on one top baseline aligned with their columns above, muted spreads sit on a second baseline beneath them, and a quiet `n=X` pill sits left of any partial-column mean. Overall counts contributing devices or groups at the active condition and branch or gate (`n = X`, appending `, Y rej.` when comparable devices have no accepted metric). Unmeasured branches do not count as rejected. Summary statistics use matched decimal places for signed voltages and SD, percentage-point SD for reliability, CoV for mobility and swing, and multiplicative GSD for the on/off ratio. Spread is omitted for a single observation.

## Technical Guide and confirmation

**?** opens a responsive 920 × 600 DIP modal. The fixed 188 DIP navy rail holds the version, **I–V**, **TLM**, **Reference** and the update or restart control. **1–3** select those sections. I–V restores the last subview, with **Transfer** and **Output** in the 54 DIP header. Press **1** again to switch between them. **←** and **→** cycle through all four pages.

Each measurement page pairs requirements and fit rules with Computer Modern equation cards. Rows in a card share one scale and use the theme’s primary ink for glyphs and fraction rules. Reference pairs shortcuts with summary statistics and supported files. All four pages fit at 1280 × 800. In shorter windows only the body scrolls. Escape, the close glyph or the backdrop dismisses the guide.

The save confirmation sits above all other controls. Save continues after success. Discard proceeds without saving. Cancel, Escape and the backdrop preserve the current session.

## Visual verification

Run `build/build-cpp.ps1 -RenderPreviews obj/previews` to exercise the WIC renderer at 96, 144 and 192 DPI. Compare `preview-transfer.png`, `preview-compact-transfer.png`, `preview-dark-transfer.png` and `preview-wide-transfer.png`. The suite also covers the launchpad, guide pages, plot focus, minimum split, live fit, snapped samples, exclusions, dielectric layers, warnings and corrupt inputs.
