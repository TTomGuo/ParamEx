# ParamEx 2.5.3 manual

[Quick start](#quick-start) · [Inputs](#instrument-files-and-dialects) · [Review](#inspect-and-review-a-fit) · [Physics](#extraction-equations) · [Statistics](#exclusion-and-cohort-statistics) · [Diagnostics](#diagnostics-and-quality-gates) · [CLI](#batch-extraction) · [Shortcuts](#shortcuts)

## Quick start

![Welcome screen with recent sessions and the folder and file pickers](images/welcome.png)

1. Run `ParamEx.exe --portable` on Windows 10 or 11 x64 to work in place. A normal installed launch registers `.paramex` for the current user. The release executable runs without Excel, Python or a TeX installation.
2. Drop a file, a folder or a saved session onto Studio. On Welcome, **Ctrl+O** opens a folder and **Ctrl+Shift+O** opens files or a session. In a populated workspace, **Ctrl+O** opens files and **Ctrl+Shift+O** opens a folder. If the recent list is short on space, scroll it with the wheel or **Page Up** and **Page Down**. Opening a session replaces the workspace after any save prompt. Opening measurements adds them to the workspace.
3. Select a device or array in the left rail. Only mixed lots show the **FET** (**1**) and **TLM** (**2**) tabs. The counts show all transistors and arrays in the lot, even while filtering. Paired Transfer and Output sweeps count as one transistor. If both sweeps are available, **Out** or **Output** selects the drain family.
4. Check the signed bias, width and channel length in µm, and areal gate capacitance in nF/cm². Review the trace, fit interval, status and diagnostic together.
5. Press **Ctrl+S** to save the review. **Ctrl+C** copies the current table and its Overall statistics. **Ctrl+E** exports the complete bundle.

![Transfer with two plots, a readout strip and the fit inspector](images/transfer.png)

The session stores references to the original inputs, SHA-256 fingerprints, geometry, exclusions and review bounds. Preserve the measurement files and their relative paths when archiving or moving a session. Studio reads and writes session format 2. The file-format version is independent of the application version.

### Try a drain sweep

Save the following as `output.csv` beside `ParamEx.exe` in a writable folder. It contains one gate step and distinct low- and high-field points.

```csv
SetupTitle,Output
Measurement.Bias,VGS,5
DataName,VD [V],ID [uA]
DataValue,0,0
DataValue,0.05,1
DataValue,0.1,2
DataValue,0.2,4
DataValue,0.7,7.7
DataValue,0.8,7.8
DataValue,0.9,7.9
DataValue,1,8
```

Open the file in Studio or run `start /wait "" ParamEx.exe --extract output.csv --out report` in Command Prompt. Check `report\Results.csv` after the command finishes.

Expect a low-field slope of 20 µS and a high-field slope of 1 µS. The CSV may show the second slope as 1,000 nS. The corresponding resistances are 50 kΩ and 1 MΩ. The high-field line crosses the current axis at 7 µA, giving an Early voltage of 7 V. This synthetic example checks units and fit selection.

The gallery below shows a different device. Its high-field fit is valid, but the near-zero region lacks three distinct voltages. The dashes for ohmic conductance and on-resistance indicate unavailable fits.

![Output sweeps with the selected gate bias, fit and conductance readings](images/output.png)

## Instrument files and dialects

| Input | How to prepare it |
| --- | --- |
| Keysight B1500A EasyEXPERT | Keep `SetupTitle`, setup records, `DataName` and each `DataValue` in acquisition order. Each header binds its own column positions. |
| Flat `.csv` or `.tsv` | Use comma or tab respectively. Put a single unambiguous header within the first 200 records. Keep metadata before the samples. |
| `.txt` or `.dat` | Both comma and tab grammars are evaluated. If both plausibly describe measurements, verify the separator and save with the corresponding explicit extension. |
| `.xlsx` | Use one flat table per measurement sheet. Matched `Setup(*)` and `List(*)` sheets share metadata. Keep separate acquisitions on separate sheets. Use measured values or stored numeric results. |
| `.paramex` | Reopen with the original inputs available. A missing or changed source is diagnosed before it can contribute a new fit. Each fit review needs an explicit sweep. If its name has no match, the source warning in Diagnostics identifies the unapplied review. Family, sweep and condition stay blank on that warning. |

### What the importer trusts

- Write delimited files as UTF-8. Quote embedded separators and line breaks. A lexical fault stops that reading at its first malformed record. Previously closed tagged blocks can survive. An open block or a flat table cannot supply a trustworthy prefix.
- A recognized acquisition control in the first field selects the tagged grammar for the file. Setup metadata alone also works above a flat header. A new title starts a fresh scope. Repeated `DataName` blocks inherit settings until redeclared. Empty padding and explicit `Comment` records do not end a sweep.
- Auto detection compares complete acquisition structures. Pasted tables inside quoted notes and malformed suffixes do not establish an independent sweep. A damaged workbook container cannot be recovered sheet by sheet, but a schema error on one decoded sheet can leave its siblings usable.
- Use one column per role and explicit units, for example `VG [V]`, `VD [mV]`, `ID [A]`, `IG [pA]` and `IS [A]`. Measured data and setup declarations share unit conversion. Unsupported or contradictory units leave a role unresolved. Equivalent declarations must agree in canonical units.
- A conflicting direct bias declaration can be resolved by the corresponding measured column. A nominal or fallback cannot repair it. A fallback drain bias is for missing bias and must be finite and nonzero.

| Family | Required evidence | Additional evidence |
| --- | --- | --- |
| Transfer | Gate voltage and drain current | Fixed drain bias for regime selection, gate current for leakage, geometry for mobility |
| Output | Drain voltage and drain current | Gate column or fixed gate bias for identity. A missing gate label produces a diagnostic. |
| TLM | Drain current, recorded or fixed drain bias, width and length per device | Gate steps for gated TLM, source and gate currents for screening, common capacitance for intrinsic mobility |

Use a TLM folder or a TLM acquisition name for length series. Length tokens such as `L50` and `50um` can supply an absent length. Verify inferred values in the right inspector. A varying drain with distinct held gate steps identifies Output. A gate scan at fixed drain identifies Transfer. A simultaneous gate and drain ramp without a resolved hold or step is ambiguous. An explicit family in a session selects the requested analysis, which still checks its input channels.

### Geometry and dielectric layers

Click anywhere in a numeric field to edit its value. The unit stays pinned at the right. Press **Enter** or **Tab** to accept a valid number or **Esc** to cancel. If you click away, Studio keeps a valid change and discards an invalid draft.

A device setting takes precedence over recorded geometry. Cohort defaults fill missing fields. **Apply W/L → All** and **Cₒₓ → All** deliberately apply the chosen values across the cohort and clear corresponding individual settings. Keep the distinct TLM channel lengths. Check the resolved values after a bulk edit.

Enter the areal gate capacitance directly in nF/cm² or open **Cₒₓ calculator** in the FET inspector. Enter a positive relative permittivity and thickness in nm for each dielectric. Use **+ Add layer** for up to four layers. Labels are optional. With thickness expressed in cm and permittivity in F/cm,

$$
C_{\mathrm{ox}}^{-1}=\sum_i \frac{t_i}{\varepsilon_0\varepsilon_{r,i}}.
$$

For example, 100 nm of a material with relative permittivity 3.9 gives about 34.53 nF/cm². A missing width, length or capacitance can leave mobility unavailable while the current fit remains useful.

## Inspect and review a fit

The 44 DIP command bar also serves as the Windows title bar. On Windows 11 the frame follows the selected theme. Drag an empty area to move the window or double-click it to maximize or restore. Press **F1** or **?** for the Technical Guide. Its Side Peek panel leaves the exposed plots undimmed so you can check a fit alongside its equation. Click a header control once to dismiss the guide. Click again to use the control. The guide and inspector block input to covered content until they finish closing. Transitions follow the Windows animation preference and stop when the view settles.

The navigator shows a result below each device or group. Check the signed bias in the header. The 34 DIP strip above the plots shows values and units for the active branch or gate. It is read-only. A dash marks an unavailable value. Amber and red dots flag warnings and errors. Use the plot or inspector to change a fit. On Transfer plots, the dot labels threshold voltage and the ring labels turn-on voltage when available.

Press **T** or click the moon or sun to switch between light and dark themes. Installed Studio remembers the choice. Below 1160 DIP, **]** opens the inspector over the plots and **Esc** closes it. In a short window, scroll the inspector with the wheel or **Page Up** and **Page Down** to reach the fit bounds. **Exclude Device** stays pinned at the bottom. Press **F** over either plot to focus it, or use its corner icon. Press **F** again or **Esc** to restore both plots. Drag the grip above the results to give either region more space. Double-click the grip to restore the default split. Click **Lot Summary** to collapse or reopen the table. These settings leave the session unchanged.

- **Transfer** uses the **Forward** or **Backward** sweep. **Dual** overlays its partner. Use **Pair** to step through additional cycles. Each sweep retains its own reviewed bounds. The strip continues to report the active branch in Dual.
- **Output** groups samples by gate voltage. The picker, plot legend and Lot Summary rows select the same branch. If a gate has both drain polarities, **−V<sub>D</sub>** and **+V<sub>D</sub>** identify separate fits.
- **TLM** shows one length fit. Use the corner icon to switch to the gate-bias plot. **Gate** limits the table to the selected gate and **Sweep** lists all gates. Select a row or use the gate picker. Entering a voltage in **Gate V<sub>GS</sub>** selects the closest measured gate, with the first in the list winning a tie. An **Ohmic** branch has no gate voltage to edit. Expand the group to inspect individual source sweeps.

**Choose a branch.** In Output and TLM groups, click **‹** or **›** to step through the list. The arrows stop at the ends. Click the value for the full list with a check next to the current branch. Scroll long lists with the wheel or **Page Up** and **Page Down**. Use **Enter** to select or **Esc** to cancel. Clicking outside also closes the list. A single branch shows a fixed value. With no branches, the picker disappears.

**Compare Transfer devices.** Click **Compare** or press **C** to overlay up to six devices, including the current one. This requires a measured Transfer trace on the selected device and at least one other device. Excluded devices do not count. Change the checks in the navigator. Choosing another sweep from an included device replaces that trace. Hover over a legend entry to dim the others. Switching to Output or TLM ends the comparison and clears its checks.

Switching workspaces clears search and status filters and restores the last selection in each workspace, including the Transfer or Output view.

Press **Ctrl+F** or **Ctrl+K** to focus **Filter FETs…** or **Filter TLM…**. The navigator opens if collapsed. Below 756 DIP wide, the filter clears and these shortcuts stay inactive until you widen the window. Type part of a device name, substrate or source path to narrow the list. **Enter** selects the first match and keeps the filter. **Esc** clears the filter while you type. To clear it after pressing Enter, click the × in the search field.

Use **All · Auto · Manual · Flagged** to narrow the list further. **Auto** shows unflagged rows without manual fits. **Manual** shows rows with a reviewed fit. **Flagged** includes exclusions, warnings, errors and missing geometry. A reviewed fit with a warning appears under both **Manual** and **Flagged**.

Hover inside a plot. The marker snaps to the nearest finite sample on the active primary trace in screen coordinates. The card shows the measured voltage and current magnitudes, with gate leakage or local transconductance where available. On the square-root and logarithmic plots, current is reported in amperes. On TLM plots, read the length and width-normalized resistance or the gate voltage, contact resistance times width and intrinsic mobility. A dash means unavailable. Moving out of the frame or opening a menu dismisses the card.

![TLM length fit with gate selection and lot summary](images/tlm.png)

Drag a blue boundary to set either limit. When the shaded interval has room to move within the measured range, drag its interior to pan both limits. Bounds snap to the sample grid. The fit preview updates as you drag. Release to commit. **Esc** cancels a drag. An editable number lifts under the pointer and shows an I-beam. Click it to enter an exact voltage, then press **Enter**. R² stays read-only. A manual fit can still fail its physical checks. Double-click inside a reviewed window or choose **Reset** to return only that plot and branch to automatic fitting. In the inspector, **Reset to Auto** clears all displayed fit windows. For saved TLM length reviews, the plot reset affects the selected gate.

## Extraction equations

The equations below use current magnitudes in A, bias in V, areal capacitance in F/cm² and a dimensionless width-to-length ratio. Convert the displayed capacitance by multiplying by $10^{-9}$. The mobility unit is cm²/(V·s).

### Transfer

Acquisition order determines the forward and backward ramps. Let $I=|I_D|$, $G=C_{\mathrm{ox}} W/L$, and $p=+1$ for an increasing gate voltage toward the on state or $-1$ for a decreasing voltage.

| Model | Fitted line | Threshold | Mobility |
| --- | --- | --- | --- |
| Saturation | $\sqrt I=mV_{GS}+b$ | $-b/m$ | $2m^2/G$ |
| Linear | $I=mV_{GS}+b$ | $-b/m-p\lvert V_{DS}\rvert/2$ | $\lvert m\rvert/(G\lvert V_{DS}\rvert)$ |

Automatic threshold fitting uses contiguous on-state samples at or above 10% of peak current. It checks slope direction, overdrive, regime and linearity. A saturation candidate with half-window slopes differing by more than 10% of the fitted slope fails the smoothness check. A forced model or a manual window can retain a warning. Inspect the warning before comparing devices.

**Choi reliability.** Let $I_0$ be the measured or interpolated current magnitude at zero gate voltage and $V_{\mathrm{pk}}$ the gate voltage at peak current $I_{\mathrm{on}}$. Use each model’s fitted slope.

$$
r_{\mathrm{lin}}=100\frac{I_{\mathrm{on}}-I_0}{|V_{\mathrm{pk}}m_{\mathrm{lin}}|},\qquad
r_{\mathrm{sat}}=100\left(\frac{\sqrt{I_{\mathrm{on}}}-\sqrt{I_0}}{|V_{\mathrm{pk}}m_{\mathrm{sat}}|}\right)^2.
$$

Both values are percentages and can exceed 100. A sweep that does not span zero lacks this reference. Reliability and $R^2$ answer different questions. A locally straight fit can differ substantially from the zero-to-peak slope.

**Swing and hysteresis.** The slope $s$ of $\log_{10} I$ against gate voltage gives $SS=1000/|s|$ mV/dec. Automatic selection searches contiguous intervals of at least four samples toward threshold and screens leakage using $I\ge 3|I_G|$ when available. The successive span and $R^2$ gates are 1 decade and 0.99, 0.5 and 0.98, then 0.3 and 0.90 with a warning. Hysteresis is the median difference in gate voltage (backward minus forward) at 31 matched log-current levels in the shared range. Discontinuities can prevent a valid comparison.

### Output

Fit current magnitude against $|V_{DS}|$. Both windows need three distinct voltages. The low-field window covers the first 30% of the measured magnitude span up to 0.2 V. Its positive slope gives $R_{\mathrm{on}}=1/g_{\mathrm{ohmic}}$. The automatic high-field window starts at 70% of the maximum magnitude.

$$
I=g_{\mathrm{ds}}|V_{DS}|+I_0,\qquad
r_o=1/|g_{\mathrm{ds}}|,\qquad V_A=I_0/g_{\mathrm{ds}},\qquad
\lambda=g_{\mathrm{ds}}/I_0.
$$

Here $I_0$ is the high-field intercept. Zero slope leaves output resistance and Early voltage undefined. A negative slope or weak fit warrants review. The table scales resistance and conductance to its labeled units.

### Transmission line method

Use at least three distinct lengths under comparable signed drain conditions at the same gate. With source current available, the channel current is the smaller of the drain and source magnitudes. Gate leakage can disqualify rows. A fixed hold uses the median current-to-voltage ratio. A swept drain uses a through-origin conductance fit up to 0.2 V magnitude with $R^2\ge0.98$.

Average repeated width-normalized resistances at each length. Fit $R_{\mathrm{tot}}W=mL+b$ in Ω·cm against $L$ in µm.

$$
R_{\mathrm{sh}}=10^4m,\qquad R_cW=b/2,\qquad
L_T=10^4 R_cW/R_{\mathrm{sh}},\qquad
\mu_0=\frac{1}{C_{\mathrm{ox}}}\left|\frac{d(1/R_{\mathrm{sh}})}{dV_{GS}}\right|.
$$

Require a positive length slope and $R^2\ge0.98$. A negative intercept invalidates contact metrics. A common width in cm converts $R_cW$ to resistance per contact. The mobility derivative needs compatible neighboring gate fits and a common positive capacitance. A break in a gate trace can signal incompatible drain populations.

## Exclusion and cohort statistics

Select a device or an individual TLM input, then press **X** or click **Exclude Device**. The device retains its source rows and fit history. Its contributions disappear from Overall, rejected counts and TLM fits. Press **X** again or click **Include Device** to restore it. A TLM group is an aggregate. Expand it to choose the member to exclude. Save the session to keep this decision.

Overall compares the active cohort, family, condition and branch or gate. Repeats are averaged within each device before pooling. Counts are metric-specific. A device with one rejected parameter can still contribute to other metrics. The footer tags partially populated columns with the contributing count in parentheses.

$$
\bar{x}=\frac{1}{n}\sum_i x_i,\qquad
SD=\sqrt{\frac{\sum_i(x_i-\bar{x})^2}{n-1}}.
$$

| Scale | Examples | Additional spread |
| --- | --- | --- |
| Ratio | Linear, saturation and intrinsic mobility, SS, K, on current, contact resistance times width, sheet resistance | $100\,SD/\bar{x}$ in percent for a positive mean |
| Log | Off current and on/off ratio | $GSD=\exp(SD(\ln x))$ when every value is positive |
| Other | Threshold, turn-on voltage, hysteresis, reliability and Output parameters | Use mean and sample SD, without CoV or GSD |

The mean is arithmetic for every scale. A single valid device has no sample spread. **Copy TSV** and **Ctrl+C** place all rows in the active table, including off-screen rows, on the Windows clipboard with condition, branch, status and Overall rows. Numeric values use round-trip precision in the column units. Missing values are blank. **Copied TSV** confirms success. Use the bundle for every family and the full review history.

## Diagnostics and quality gates

| Indication | How to proceed |
| --- | --- |
| Auto or Manual | Identifies window provenance. Check quality independently. |
| Warn | Read the rail notice. A finite value can contribute. Check slope changes, overdrive, readback noise or leakage. |
| Geometry | Verify positive W, L and capacitance and confirm their units. |
| Rejected or blank | Read the active reason and inspect `Results.csv` and `Diagnostics.csv`. A missing parameter is never interpreted as zero. |
| Mixed VDS | Separate fixed holds, opposite polarities and incompatible signed sweep endpoints. Compare like conditions. |
| Excluded | The operator omitted this device from aggregation. Include it again to recalculate. |
| Source mismatch | Restore the fingerprinted source or import the revised measurement into a separate session. |

Scroll over a long notice to see its remaining lines. Check both the metric reason in Results and the file or group messages in Diagnostics. A corrupt workbook may require a fresh export from the instrument.

## Save a figure or replay a fit

Choose **Export → Replayable session (.paramex)** to save a snapshot without changing the active session. Open the snapshot in Studio or pass it directly to `--extract`. Keep the referenced measurements available.

Studio places snapshots, 300 DPI PNGs, SVGs, results CSVs and summary TSVs in `ParamEx exports` under the working directory. Names use the device or lot and local time, for example `TFT A07-20261215-093015.paramex`. Repeated exports in one second add `-2`, `-3` and so on. Folder imports skip these generated CSV and TSV files. The navigator shows the destination. Workbook and bundle exports let you choose a location.

Use **Save As** to choose a path and continue working in the new session.

## Batch extraction

Run `ParamEx.exe --version` or `ParamEx.exe -V` to print `ParamEx 2.5.3` and exit with code 0 without opening Studio.

Use a separate destination per run. Existing bundle files in that directory can be replaced. In Command Prompt, wait for the Windows executable before reading its status.

```bat
start /wait "" ParamEx.exe --extract "data\run 01" --out "reports\run 01"
set "rc=%ERRORLEVEL%"
echo ParamEx returned %rc%
```

Pass one or more measurement paths or a saved session in place of the input directory. To reproduce reviewed fits, use the saved session and its original inputs.

| Code | Meaning |
| --- | --- |
| 0 | Bundle written without failed metrics, source warnings or analysis diagnostics. Review individual warning flags as needed. |
| 1 | Usage, loading or publication failed. Read standard error and check paths and permissions. |
| 2 | Bundle written with source warnings, analysis diagnostics, absent or failed metrics, or an empty session. Inspect the exported records before accepting the run. |

`results.xlsx` contains Results, Summary and Diagnostics. Their CSV counterparts are `Results.csv`, `Summary.csv` and `Diagnostics.csv`. Summary has two header rows. `session.paramex` records the replay configuration. The CLI performs no interactive installation or update checks.

## Shortcuts

| Action | Keyboard or pointer |
| --- | --- |
| Open folder / files or session on Welcome | Ctrl+O / Ctrl+Shift+O, or drop paths |
| Open files or session / folder in a lot | Ctrl+O / Ctrl+Shift+O, or use Open Lot |
| Save / Save As / export bundle | Ctrl+S / Ctrl+Shift+S / Ctrl+E |
| Switch themes | T or the sun or moon button |
| Move focus and activate a command | Tab or Shift+Tab, then Enter or Space |
| Focus Filter FETs… or Filter TLM… | Ctrl+F or Ctrl+K |
| Compare Transfer devices | C when at least two included devices have measured traces |
| Toggle navigator / inspector | [ / ] |
| Focus / restore plots | F, Z or the corner icon, Esc to restore |
| Resize / reset plots and results | Drag / double-click the divider |
| FET or TLM workspace (when both are present) | 1 / 2 or Ctrl+1 / Ctrl+2 |
| Next / previous device or group | J / K or Down / Up |
| Forward or Backward sweep | A / B, or click Dual for comparison |
| Step through Output or TLM branches | Tab to the picker, then Left / Right or Home / End. The wheel steps while hovered or focused. |
| Choose from the branch list | Click the voltage or press Enter, Space or Down on the picker. Use arrows, Home / End or Page Up / Page Down. Enter or Space selects, Esc cancels. |
| Inspect / resize / pan | Hover sample / drag boundary / drag shaded band |
| Set exact bound / restore Auto | Click bound / double-click a manual window or use Reset |
| Include or exclude / copy table | X / Ctrl+C |
| Source actions | Right-click, Menu key or Shift+F10 |
| Commit / cancel | Enter / Esc in the editor. Esc also cancels a drag or dismisses a menu. |
| Scroll | Wheel over rail, notice, results or guide |
| Technical Guide | **F1** or **?** opens the current view. **1–4** select **Transfer**, **Output**, **TLM** or **Shortcuts**. **←** and **→** cycle pages. **Esc** or **F1** closes the guide. |

[Dark Transfer view](images/dark.png) · [Back to the project](../README.md) · [Architecture and detailed contracts](../ARCHITECTURE.md)
