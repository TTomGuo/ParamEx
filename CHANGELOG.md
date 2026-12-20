# ParamEx changelog

Entries follow Git tag creation dates. For lightweight tags the date comes from the tagged commit.

## [2.5.3] - 2026-12-20

- ParamEx now fits Transfer curves, reads and fits Output CSV sweeps, and recalculates sessions faster. Numeric results matched bit for bit on the reference sweeps.
- The **Inspector** and **Compare** toolbar icons have sharper strokes and higher contrast at 96 DPI in both themes.
- Pixel tests cover every control at 96 and 192 DPI and check readings and labels against extracted values at 96, 120, 144 and 192 DPI. All ten native test groups run under MSVC AddressSanitizer and Clang UBSan.
- XLSX imports now apply the same `CT_Rst` rules to shared and inline strings, enforce one SpreadsheetML namespace per part and check XML 1.0 declarations and processing instructions.
- The XLSX reader checks tag balance inside `extLst` and ignores extension data when reading measurements. This includes extensions in `autoFilter`, `filterColumn`, `sheetView` and `conditionalFormatting`.
- Transfer now explains when the on/off current ratio exceeds the numeric range.
- Studio uses `waitForDesktop` to detect completed work even when the Windows message queue is full (error 1816). The title bar’s **Close** button releases mouse capture when the window loses activation.

## [2.5.2] - 2026-12-18

- The **Dielectric** row now draws the C<sub>ox</sub> calculator label and its expand or collapse symbol above the cached background, keeping both visible.
- Improved text contrast across interactive controls in both themes. Enabled tabs now look distinct from disabled tabs even before you hover.
- Added permanent 192 DPI tests for control labels, icons and contrast. The tests compare cached and single-pass renders pixel by pixel in both themes.

## [2.5.1] - 2026-12-18

- Output and TLM now share a V<sub>GS</sub> picker. Step through measured branches with the arrows, keyboard or mouse wheel, or choose one from the list.
- **Compare** appears only in Transfer and requires measured traces from at least two included devices. Leaving Transfer clears the comparison.
- Disabled controls no longer drag the window. Cursors and hover highlights follow the visible target, including editable plot bounds and movable fit windows.
- The guide and inspector block input to covered controls until they finish closing. Canceling a drag releases the pointer. Inline editors close when their fields disappear.
- The TLM header and Lot Summary preserve V<sub>DS</sub> precision so nearby setpoints stay distinct. A gate entry halfway between two measured values selects the first.
- Warnings for saved reviews that no longer match a sweep identify the source file and leave unrelated measurements unchanged.

## [2.5.0] - 2026-12-17

- Welcome places recent sessions beside the open actions. The inspector aligns geometry fields, fit bounds and one-click regime selection.
- Transfer, Output and fitted TLM groups put readings in a 34 DIP strip. Transfer direction changes preserve plot alignment.
- Studio restores the window within the current monitor work area. On small screens, the Open actions stay clear of the title bar, fit controls stay inside the plots and the inspector scrolls above its fixed footer. Native menus follow the Studio theme on supported Windows builds.
- Session loading now uses the current scoped fit records. The updater requires versioned executable names and verifies the release digest.
- Added deterministic parser mutations, file-lock and rollback tests, layout sweeps, a second compiler check and a 192 DPI gallery.

## [2.4.2] - 2026-12-16

Shared numeric formatting and header detection across input and report paths. Indexed source and sweep lookups, reduced repeated work in Transfer fits and kept drag feedback on existing controls.

## [2.4.1] - 2026-12-16

Used native control cursors and a crosshair for live plot samples.

## [2.4.0] - 2026-12-16

Introduced the Stellar palette, a centered start view and compact inspector. Kept edits docked and synchronized cursors with capture and overlays.

### Recorded measurements

The 2.4.0 x64 executable measured 874,496 bytes (854 KiB) with 18 Windows imports. The results below reproduce the benchmark in that tag’s README. They describe that build and machine only.

| Workload | Median | p95 |
| --- | ---: | ---: |
| Parse 100 files | 17.780 ms | 18.227 ms |
| Parse and extract 100 files | 43.950 ms | 45.544 ms |
| Drag a fit handle | 65.200 µs | 211.300 µs |
| Hover over a button | 42.100 µs | 61.500 µs |
| Interactive event, layout and drawing | 52.500 µs/frame | 199.600 µs/frame |
| Interactive frame including Surface presentation | 0.49505 ms/frame | 1.32270 ms/frame |

Each column gives the median of that statistic across five local runs. One warmup and five timed passes processed 80 EasyEXPERT CSVs and 20 two-sheet XLSX workbooks covering Transfer, Output and TLM. A hidden 1280 × 800 window at 96 DPI received 100 handle moves and 100 hover changes. Only the final row includes Surface presentation.

## [2.3.0] - 2026-12-12

Added Light and Dark themes, plot focus, a resizable summary, snapped sample inspection, live fit previews, exclusion and clipboard TSV export.

## [2.2.2] - 2026-12-08

Checked the latest release page before querying the API and published `SHA256SUMS.txt` with the Windows executable.

## [2.2.1] - 2026-12-08

Aligned Technical Guide navigation with the measurement views and embedded Computer Modern equation outlines.

## [2.2.0] - 2026-12-08

Combined Transfer and Output in one workspace alongside TLM. Added the dielectric stack calculator, mobility reliability factors, regime selection and save confirmation.

## [2.1.6] - 2026-12-07

Source snapshot containing the desktop and batch tools, EasyEXPERT and delimited imports, and paired Setup and List workbook support.

## [2.1.5] - 2026-12-06

Improved save handling, device identity and measured bias classification. Added isolated desktop replay of fit drags and identified locked output files.

## [2.1.4] - 2026-12-04

Kept Transfer scales tied to measured curves, avoided starting a review on unchanged bounds and added Windows release builds and attestations.

## [2.1.3] - 2026-12-03

Updated C++ storage and numeric conversion, tightened Transfer fits and expanded invariant tests.

## [2.1.2] - 2026-12-02

Added per-user installation for interactive Studio.

## [2.1.1] - 2026-12-02

Added the 256-pixel Explorer icon.

## [2.1.0] - 2026-12-02

Added verified background release updates.

## [2.0.0] - 2026-12-02

Introduced the native C++20 Windows Studio and batch CLI for Transfer, Output, TLM and dielectric measurements.

## [1.0.0] - 2026-09-16

The first tagged desktop app reviewed Transfer and transmission line measurements and exported CSV results.
