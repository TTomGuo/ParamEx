# ParamEx 2.5.3 Studio design

This specification governs `src/ui/`, `src/platform/`, and `resources/`. The portable engine (`src/core`, `src/io`, `src/physics`) also serves the headless CLI (`--extract`). Studio ships as a single executable and uses Windows inbox graphics libraries.

## Studio layout

The nominal minimum client size is 1024 × 680 device-independent pixels (DIP). Windows caps the framed minimum at the current monitor’s work area. A populated window has four zones. A command header spans the navigator, analytical stage and inspector. The stage includes Lot Summary below the plots. Plot focus and split ratio belong to the current window. Below 1160 DIP the inspector collapses first. At 1024 × 680 the 244 DIP navigator leaves 780 DIP for the plots and Lot Summary. **]** or the pane button slides the inspector over the stage without moving the plots. **Esc** closes it. Returning to a wider window restores the previous dock setting.

When the monitor work area cannot fit the nominal minimum, Studio reduces the header below 1024 DIP and uses the 52 DIP rail below 756 DIP. The drawer needs a stage at least 512 DIP wide and a client height of at least 500 DIP. Otherwise it stays folded without a draggable splitter. Returning to a larger window restores the pane preferences. A plot with no room for a positive frame has no interactive frame.

### Windows and Explorer

On first launch, Studio centers the window on the pointer’s monitor at 80% of its usable width and height, up to 1600 × 980 DIP. Below 1120 DIP wide or 720 DIP high it opens maximized. The normal bounds always fit the work area. The target is an outer rectangle in physical pixels. The minimum includes non-client chrome at the monitor DPI. `WM_GETMINMAXINFO` caps it at the work area and `WM_DPICHANGED` uses the suggested rectangle and refreshes the metrics. One DIP is one physical pixel at 96 DPI and two at 192 DPI.

Closing saves the normal screen bounds, DPI and maximized state in `%LOCALAPPDATA%\ParamEx\window.json`. A minimized close leaves the file alone. Working-area offsets convert `WINDOWPLACEMENT` coordinates to screen pixels. Negative monitor origins are valid. Invalid rectangles, a DPI outside 48–960, bad JSON or a file over 1024 bytes cause a fresh placement. Restore scales the size to the nearest connected monitor and keeps the whole frame inside its work area. Portable mode and `PARAMEX_TEST_MODE=1` skip placement persistence.

The [embedded manifest](resources/ParamEx.manifest) selects PerMonitorV2 and Common Controls v6 for Windows 10 and 11. Studio passes its HWND to `IFileDialog::Show`. Open Measurement Files, Open Measurement Folder, Save ParamEx Session and Export Excel Workbook each call `SetClientGuid` with a distinct stable ID before setting the title or options. Explorer chooses the initial bounds and can remember folders and geometry separately. A fresh profile or cleared history can change the first size. Studio does not hook or resize these dialogs.

A private-desktop check at 192 DPI used fresh test GUIDs for the files and folder pickers. Windows opened both at 1920 × 1080 physical pixels. After resizing and visiting different folders, each reopened at its own folder and dimensions (1780 × 996 and 1650 × 910). Those sizes describe that desktop only.

Context and system menus keep native keyboard navigation. On Windows 10 1903 and later, Studio requests the matching menu theme at startup and on theme changes. High contrast retains the system choice. Missing UxTheme exports leave the Windows default intact.

### Studio palette and contrast

**T** or the moon/sun switches themes. Installed Studio remembers the choice in `%LOCALAPPDATA%\ParamEx\theme.txt`. A missing or invalid setting defaults to Light. Portable mode keeps preferences in memory. The same palette supplies DWM caption, border and text colors.

| Role | Light | Dark |
| --- | --- | --- |
| Canvas / navigator | #F7F8FA / #F1F3F6 | #131925 / #171F2C |
| Welcome canvas | #F6F8FC | #131925 |
| Surface / input | #FFFFFF / #FAFBFC | #1C2533 / #212C3B |
| Hairline / grid | #D9DEE7 / #E7EAF0 | #354155 / #2B3648 |
| Text / secondary / scroll thumb | #1B2332 / #596579 / #8791A1 | #E6EAF1 / #A4B0C2 / #68758B |
| Accent / hover / selection | #315CCB / #264CA8 / #E8EEFF | #7998E8 / #91AAEF / #293A5C |
| Cyan | #187C91 | #62C4D4 |
| Success | #36765A / #E5F1EA | #77B99A / #263A33 |
| Warning | #8A6415 / #F5EEDC | #D8B66D / #443A28 |
| Error | #A23B52 / #F7E8EC | #DB8295 / #472D38 |
| Information | #2C6F9B / #E7F0F7 | #74B2D6 / #263947 |

The six series use blue (#315CCB / #8AA4FF), cyan, green, rose (#A23B52 / #E08BA0), violet (#716BAE / #B4A9ED) and amber, in order. Small error labels use rose on the error fill. Status text, dashed fits, a turn-on ring and struck excluded names supplement color. Dual shows the paired Transfer branch at reduced opacity.

The table gives minimum WCAG relative-luminance ratios across the indicated token pairs in [the Studio palette](src/ui/studio.cpp), rounded to two decimals. The text threshold is 4.5∶1 and the chart threshold is 3∶1. The table covers settled text and opaque series strokes. Disabled segments, Compare, picker arrows and compact button labels use secondary ink. Enabled segments use a 50∶50 blend of secondary and primary ink at rest and primary ink on hover or selection. The [control test](tests/studio_pixels.cpp) checks both themes at 96 and 192 DPI, including the extra 4.9% accent tint on pressed rows. It measures foreground against rendered fills and compares cached and single-pass window renders on a WIC bitmap. The metric strip, selected row, mode labels, picker and disabled segments also have 120 and 144 DPI samples.

At 96 DPI the pane outline and divider sit on pixel centers. The Compare graph uses 1.5 DIP strokes with a half-pixel vertical offset. Previously the straight pane strokes split across adjacent pixels and the graph lost contrast at the centers of its diagonal segments. The test samples these strokes independently of the surrounding button and focus ring.

| Measured pair set | Light | Dark |
| --- | ---: | ---: |
| Primary, muted and link text on canvas, navigator, surface, input and selected fill | 5.08 | 4.96 |
| Success, warning, rose error and information text on matching status fills | 4.64 | 4.92 |
| Primary action text on normal and hover fills | 5.96 | 6.26 |
| Primary, muted, warning and error readout text on the stage | 5.36 | 5.61 |
| Six full-opacity series on the stage | 4.75 | 6.15 |

DirectWrite uses Segoe UI with tabular figures. Titles are 13 DIP, body text 12 DIP and labels 11 DIP. Emphasis uses Semibold below 18 DIP and Bold at larger sizes. The Technical Guide renders Computer Modern equations from outlines.

### Elevation and motion

Structural rules are 1 DIP. Rows and fields use a 4 DIP radius, buttons and segment thumbs 6 DIP, floating cards 10–12 DIP. One Direct2D rounded-rectangle falloff provides three shadow levels without bitmap allocation. Thumbs, primary actions, active handles and interactive pills use level 1. Popovers, floating sample readouts and panel edges use level 2. Save and Export use level 3 above a theme-aware scrim. Rail and table rows stay flat.

Cubic ease-out runs on demand for 100–180 ms. Pointer feedback, selected tabs, focus rings, panels and dialogs settle before the frame timer stops. Dragging and sample readouts respond immediately. Studio honors Windows and Remote Desktop animation preferences. WIC previews and tests snap unless a test opts into motion.

Use `IDC_ARROW` over buttons, rows, gate picker segments, R² and read-only chips. Only inline text links use the hand. Editable fields and plot bounds use `IDC_IBEAM`. Only the editable number under the pointer lifts from the chip. Live plot samples use the crosshair.

The 8 DIP fit-edge zones take priority and use `IDC_SIZEWE`. Show `IDC_SIZEALL` only inside an ordered, shaded interval that can translate within the measured range. A full-span fit still has working edges. Elsewhere in the frame, show the crosshair when the plot has a finite sample and the arrow otherwise. The Lot Summary divider uses `IDC_SIZENS`.

A drag keeps its cursor until release or cancellation. Shift, Ctrl and Alt leave the drag intact. Escape, capture loss and resizing cancel it. A held ordinary click still tracks hover and sample motion. Only the original control can appear pressed. Covered or clipped controls have no hover feedback.

**Tab** and **Shift+Tab** move a 2 DIP focus ring. **Enter** or **Space** activates the focused command. Use **Enter** to start typing in the rail filter. Open menus and dialogs limit navigation to their own choices.

## Welcome C

[Welcome with two recent sessions](docs/images/welcome.png)

Below the 44 DIP title bar, Recent sessions occupies the same 244 DIP as the open lot navigator. A hairline separates its surface from the canvas. Each of up to five rows shows a document icon, a semibold filename and the parent folder. Long paths shorten in the middle. Rows start unselected. The hover × removes only the entry. Studio prunes stale paths. An empty rail says “No recent sessions yet”. The product name and version share the Open Lot footer baseline. A named empty document keeps Save in the title bar.

The full-size canvas centers a 460 × 400 DIP block with the 46 DIP mark, title, description, two equal pickers, drop hint and shortcut table. The pickers and recent rows activate on release inside the pressed target. Tab starts with the folder and files pickers, then visits recent sessions and the header controls. On Welcome, **Ctrl+O** opens a measurement folder, **Ctrl+Shift+O** opens files or a session, **T** toggles the theme and **?** opens the Shortcuts page. In a populated workspace **Ctrl+O** opens files and **Ctrl+Shift+O** opens a folder.

Dragging files, folders or a session over Welcome draws a dashed accent outline inside the canvas. The layout stays fixed. Below 668 DIP wide the rail narrows until it reaches 168 DIP. Below 480 DIP wide it moves under the actions and uses up to 276 DIP for its heading, five 40 DIP rows and footer. The canvas keeps at least 152 DIP for the two pickers, title, drop hint and a notice. A compact 314 DIP block drops the shortcut table first, then the logo and subtitle if needed. At 416 × 320 DIP the rail shows one complete row. The wheel or **Page Up** and **Page Down** reveal the rest.

Dropping measurements appends them. Dropping a session requests replacement. A full-client wash and inset outline indicate an active drop over a populated workspace. The save prompt blocks drops.

## Command header

The 44 DIP command header integrates the Windows title bar. On Windows 11 the frame follows the theme and requests rounded corners. Drag an empty area to move the window, double-click to maximize or restore, or right-click for the system menu. The same gestures work across the top of Welcome. Three 46 DIP caption buttons sit at the right edge in both views. Painted controls reserve their full footprints from caption drag, including disabled segments, labels, padding and static values.

The header holds the navigator toggle, brand, session and selected device or group. Names shorten in the middle as space narrows. The session area opens Save and Save As. A bullet marks unsaved changes in the session name and window title.

At the normal minimum and above, reserve the full Transfer selector and optional pair slot. The 136 DIP Transfer/Output and Gate/Sweep tracks share a left anchor. If the reduced header cannot fit the track and picker together, use a 74 DIP track with Tr/Out or Gate/All. Breadcrumbs stay inside their own slot. Workspace utilities anchor to the caption divider. Welcome packs theme and guide next to the divider because it has no inspector or export commands.

Transfer uses **Forward**, **Backward** and **Dual**, abbreviated to **Fwd**, **Bwd** and **Dual** on a tight track. **Compare** appears only on Transfer. Mute it and remove its hit target and Tab stop unless the selected device and at least one other included device have measured Transfer traces. Leaving Transfer clears the comparison and its checks. Keep the theme, guide, inspector and Export commands in place with 8 DIP gaps. Export ends 12 DIP before the caption divider. **Export → Replayable session (.paramex)** writes a snapshot without changing the active document.

### Gate picker

Output and TLM groups use the same command slot, 8 DIP after the mode track. The rounded surface measures 164 × 28 DIP, or 136 × 28 DIP below 1160 DIP. Use a 6 DIP radius, a 1 DIP edge and two hairline dividers. The 28 DIP end buttons step backward and forward. The center shows the gate in primary ink with a downward chevron. Use the smaller label size to fit signed values on compact tracks. For longer labels, preserve voltage and polarity first. Tint only the segment under the pointer. End buttons stop at the first and last branch and use secondary ink when disabled.

A single branch becomes a static value without chevrons, focus or hover. Omit the picker for an empty list. Multiple branches share one Tab stop. **Left** and **Right** step, **Home** and **End** jump to the ends, and the wheel steps when hovered or focused. **Enter**, **Space** or **Down** opens an anchored list with a checkmark on the active branch. Show up to 12 rows of 28 DIP each. List entries retain signed drain polarity and the Ohmic label. Use the wheel, arrows, **Page Up**, **Page Down**, **Home** or **End** to navigate. Click a row or use **Enter** or **Space** to select. **Esc** or an outside click dismisses the list.

## Device navigator

The 244 DIP navigator collapses to 52 DIP with **[**. Press **Ctrl+F** or **Ctrl+K** to dismiss popovers, reopen the navigator and focus **Filter FETs…** or **Filter TLM…**. Below 756 DIP wide, the forced 52 DIP rail has no filter field. Entering that layout clears the query and focus. Both search shortcuts stay inactive until the field can be shown. The caret stays visible while typing and follows the Windows blink setting when idle. Only mixed lots show **FET · N** and **TLM · M** above search. Each count covers the whole lot. Switching clears search and status filters and restores the selected sweep or array. Single-family lots put search at the top. The **All · Auto · Manual · Flagged** filters sit below search. Their widths follow the labels with equal horizontal padding. **Open Lot** stays at the bottom.

- FET and TLM rows share a 50 DIP pitch and 10 DIP side insets. Filter widths reserve the larger tab count. The full row reveals the remove action on hover where available. Status badges and Compare checks leave the Out target fixed. **C** toggles comparison of up to six Transfer devices including the active device. A second sweep from the same peer replaces its trace in place.
- Expand a group to inspect members. Right-click for source identity, location, inclusion and removal. Removing a record leaves its file intact.
- Long notices above Open Lot scroll independently of the device list. A rejected source without curves shows a reason in the stage.

## Inspector A and gate capacitance

The 268 DIP inspector toggles with **]**. **Device Geometry** pairs a 76 DIP label with a 156 × 28 DIP cell across an 8 DIP gap. Rows use a 35 DIP pitch. The **Dielectric** disclosure sits directly below **Gate Cₒₓ** and expands the stack in place, above **Cₒₓ → All** and the section divider. Each editable cell opens a native Windows editor. Enter or Tab commits a valid value, Escape cancels and an invalid explicit commit retains focus. Clicking outside commits valid text or discards an invalid draft. If a layout change hides or clips the target, close the editor and discard its draft.

**Apply W/L → All** applies dimensions across the current cohort. **Cₒₓ → All** applies normalization independently. Individual edits remain local. The **Cₒₓ calculator** supports up to four dielectric layers with optional labels, relative permittivity and thickness in nm. Complete layers combine in series. Blank rows have no effect and partial layers cannot supply capacitance. TLM exposes gate voltage or individual length, width, capacitance and fallback drain bias.

Numeric fields keep the value on the left and pin the muted unit 9 DIP from the right edge. Unset values, Ohmic and dimensionless εᵣ have no suffix. Clicking anywhere in a field focuses the whole box. The native editor covers only the number, keeping the unit and any layer prefix visible.

**Extraction & Fit** starts with **Regime** for Transfer. Select **Auto**, **Lin** (linear) or **Sat** (saturation) in one click. Tab or Shift+Tab moves focus, Enter or Space selects the focused option and Left or Right selects the adjacent option with wraparound. The active pill uses the same 160 ms cubic motion as the mode switch.

**Vₜₕ / µ (V)** and **SS (V)** for Transfer or **Output (V)** for Output pair two 68 DIP fields across a 20 DIP arrow gutter. The row label carries the voltage unit. **Reset to Auto** clears the displayed fit windows together. **Reset** on a plot clears only that window.

Right-align inspector links 14 DIP from the edge. Pin **Exclude Device** or **Include Device** opposite **Open Lot**, 8 DIP above the bottom with a 1 DIP rule above the footer. Only individual sources have this action. When the fields exceed the available height, the inspector body scrolls with the wheel or **Page Up** and **Page Down**. The body clips above the footer. Only fully visible controls accept input.

## Measurement stage

### Option B readout strip

Transfer, Output and fitted TLM groups with curves have a static 34 DIP readout strip on the stage surface. A 1 DIP bottom rule separates it from the plots. Soft vertical rules separate only the groups below.

- Transfer groups threshold, mobility and reliability together, then swing and on/off ratio, then threshold shift.
- Output groups high-bias conductance, output resistance and Early voltage separately from ohmic conductance and on-resistance.
- TLM groups width-normalized and paired contact resistance, then sheet resistance and transfer length, then intrinsic mobility.

The strip reserves 12 DIP on each side. Muted 10.5 DIP semibold labels, primary 12.5 DIP semibold tabular values and muted 10.5 DIP regular units share a baseline. Label-to-value spacing starts at 5 DIP and value-to-unit spacing at 3 DIP. Measured text sets the gap between readings to 8–36 DIP before scaling. A group boundary takes two gaps around a 16 DIP rule. Text and gaps shrink together only when the minimum gaps cannot fit. Missing values show a dash. Only Warn and Err tint the label and add a 6 DIP dot in amber or red. The strip keeps the arrow cursor and has no hover or click targets. R² stays in the plot fit chip and review mode stays outside the strip.

### Plot controls

| Analysis | Selection | Plots |
| --- | --- | --- |
| Transfer | Forward, Backward, Dual and the active pair | Threshold and mobility alongside subthreshold swing and leakage |
| Output | Gate picker, legend or Lot Summary row | Drain sweeps and the active high-field tangent |
| TLM | Gate picker, numeric gate entry, Lot Summary row or group member | Length regression, gate-bias sweep or a raw source |

Plot headers reserve room for Reset so switching devices keeps the fit chip and zoom control anchored. If the full chip will not fit between the 12 DIP plot insets, the chip drops R² and fits both editable limits in the remaining width. Focus the plot to see the full chip. **Copy TSV** stays at the right of the drawer header. The threshold dot and turn-on ring carry voltage tags. **F** or **Z** focuses the Transfer plot under the pointer, defaulting to the first plot. Use the same key or **Esc** to return. In a TLM group, the corner control switches between length and gate-bias plots.

Hover snaps to the nearest measured sample in screen space. Drag a handle to change one endpoint or move the shaded band to pan. Release commits and Escape discards the draft. Click a bound for exact entry. Double-click inside a manual window to restore Auto.

The divider above Lot Summary has a 32 × 3 DIP grip. Dragging sets the plot share to 32–74%, subject to minimum pane heights. Double-click restores the 70% default.

### Lot Summary

The 34 DIP title bar toggles the table and provides **Copy TSV**. A 31 DIP column header and 34 DIP Overall footer stay pinned around scrolling 32 DIP rows. **X** toggles exclusion for the selected device. Exclusion removes its contribution to aggregate statistics and TLM fits. **Ctrl+C** copies all rows and statistics at full precision in display units.

Columns share a 12 DIP gap across headers, values and statistics. Overall places means, spreads and available sample counts on a single baseline. A parenthesized count identifies a partial population. Narrow columns omit the spread first. Signed voltages and reliability use SD, mobility and swing use CoV, and the on/off ratio uses multiplicative GSD.

## Technical Guide and confirmation

**F1** or **?** opens the Technical Guide to the current analysis in a right-hand Side Peek panel up to 680 DIP wide. It slides in below the command header over 180 ms without dimming the plots. Page changes cross-fade over 140 ms. Wheel scrolling reaches its target in 140 ms. A 56 DIP header holds the title, version and close button. Beneath it, a single segmented control selects Transfer, Output, TLM or Shortcuts. Press **1–4** to jump to a page or **←** and **→** to cycle. **Esc**, **F1**, the close button or a click outside dismisses the guide. Clicking a header command dismisses the guide without firing the command. The guide and inspector block input to covered content throughout their exit animations.

The reading column has 28 DIP side margins. Measurement pages start with a two-column table of inputs and rules. Each formula group has a short explanation and a full-width equation band. Shortcuts groups keycaps by task, followed by summary statistics and supported files. A fixed 48 DIP footer keeps update actions available while scrolling.

The save confirmation sits above all other controls. Save continues after success. Discard proceeds without saving. Cancel, Escape and the backdrop preserve the current session.

## Visual verification

Run `./build/build-cpp.ps1 -RenderPreviews obj/previews` to exercise WIC at 96, 144 and 192 DPI. [The preview fixture](tests/previews.cpp) draws a 1280 × 800 DIP client at 192 DPI for the gallery, giving 2560 × 1600 physical pixels per image. The [documentation check](build/check-docs.py) decodes the PNGs, verifies their density and compares all pixels against these generated files.

| Gallery | Generated preview |
| --- | --- |
| [Transfer Light](docs/images/transfer.png) | `preview-qa-light-transfer-192.png` |
| [Transfer Dark](docs/images/dark.png) | `preview-qa-dark-transfer-192.png` |
| [Output](docs/images/output.png) | `preview-qa-light-output-192.png` |
| [TLM](docs/images/tlm.png) | `preview-qa-light-tlm-192.png` |
| [Welcome C](docs/images/welcome.png) | `preview-qa-light-welcome-192.png` |

The suite also covers the welcome hub, guide pages, plot focus, minimum split, live fit, snapped samples, exclusions, dielectric layers, warnings and corrupt inputs.
