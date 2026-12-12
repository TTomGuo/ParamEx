# ParamEx 2.3.0 manual

[Quick start](#quick-start) · [Inputs](#instrument-files-and-dialects) · [Review](#inspect-and-review-a-fit) · [Physics](#extraction-equations) · [Statistics](#exclusion-and-cohort-statistics) · [Diagnostics](#diagnostics-and-quality-gates) · [CLI](#batch-extraction) · [Shortcuts](#shortcuts)

## Quick start

1. Run `ParamEx.exe --portable` on Windows 10 or 11 x64 to work in place. A normal installed launch registers `.paramex` for the current user. The release executable runs without Excel, Python or a TeX installation.
2. Drop a file, a folder or a saved session onto Studio. **Open** also offers a file picker and a folder picker. Opening a session replaces the workspace after any save prompt. Opening measurements adds them to the workspace.
3. Press **1** for a transistor or **2** for a length series. Select a device or group in the left rail. If both sweeps are available, **Out** or **Output** selects the drain family.
4. Check the signed bias, width and channel length in µm, and areal gate capacitance in nF/cm². Review the trace, fit interval, status and diagnostic together.
5. Press **Ctrl+S** to save the review. **Ctrl+C** copies the current table and its Overall statistics. **Ctrl+E** exports the complete bundle.

![Reviewing a measured transfer point in Studio](images/transfer.png)

The session stores references to the original inputs, SHA-256 fingerprints, geometry, exclusions and review bounds. Preserve the measurement files and their relative paths when archiving or moving a session. Studio reads session versions 2 and 3 and writes version 2. The file-format version is independent of the application version.

### Try a drain sweep

Save the following as `output.csv` in a new folder. It contains one gate step and distinct low- and high-field points.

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

Expect a low-field slope of 20 µS and a high-field slope of 1 µS. The corresponding resistances are 50 kΩ and 1 MΩ. The high-field line crosses the current axis at 7 µA, giving an Early voltage of 7 V. This synthetic example checks units and fit selection.

## Instrument files and dialects

| Input | How to prepare it |
| --- | --- |
| Keysight B1500A EasyEXPERT | Keep `SetupTitle`, setup records, `DataName` and each `DataValue` in acquisition order. Each header binds its own column positions. |
| Flat `.csv` or `.tsv` | Use comma or tab respectively. Put a single unambiguous header within the first 200 records. Keep metadata before the samples. |
| `.txt` or `.dat` | Both comma and tab grammars are evaluated. If both plausibly describe measurements, verify the separator and save with the corresponding explicit extension. |
| `.xlsx` | Use one flat table per measurement sheet. Matched `Setup(*)` and `List(*)` sheets share metadata. Keep separate acquisitions on separate sheets. Use measured values or stored numeric results. |
| `.paramex` | Reopen with the original inputs available. A missing or changed source is diagnosed before it can contribute a new fit. |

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

Use a TLM folder or a TLM acquisition name for length series. Length tokens such as `L50` and `50um` can supply an absent length. Verify inferred values in the rail. A varying drain with distinct held gate steps identifies Output. A gate scan at fixed drain identifies Transfer. A simultaneous gate and drain ramp without a resolved hold or step is ambiguous. An explicit family in a session selects the requested analysis, which still checks its input channels.

### Geometry and dielectric layers

A device setting takes precedence over recorded geometry. Cohort defaults fill missing fields. **W/L → All** and **Cₒₓ → All** deliberately apply the chosen values across the cohort and clear corresponding individual settings. Keep the distinct TLM channel lengths. Check the resolved values after a bulk edit.

For a single dielectric, enter its areal capacitance directly or open **Cₒₓ calculator**. For a stack, enter one to four positive relative permittivities and thicknesses in nm. Labels are optional. With thickness expressed in cm and permittivity in F/cm,

$$
C_{\mathrm{ox}}^{-1}=\sum_i \frac{t_i}{\varepsilon_0\varepsilon_{r,i}}.
$$

For example, 100 nm of a material with relative permittivity 3.9 gives about 34.53 nF/cm². A missing width, length or capacitance can leave mobility unavailable while the current fit remains useful.

## Inspect and review a fit

The sidebar shows a quick result below each device or group. Read the signed condition in the ribbon, then check the larger values and units above the plots. The blue accent marks mobility, output conductance or width-normalized contact resistance. On Transfer plots, the dot labels threshold voltage and the ring labels turn-on voltage when available.

Press **T** or click the moon or sun to switch between light and dark themes. Press **Z** over either plot to focus it, or use its corner icon. Press **Z** again or **Esc** to restore both plots. Drag the grip above the results to give either region more space. Double-click the grip to restore the default 54% plot share. These settings leave the session unchanged.

- **Transfer** uses the selected forward or reverse branch. **Both** overlays its partner. **Pair** steps through additional cycles. The status header identifies the active branch when both are visible.
- **Output** groups samples by gate voltage. Select the gate button, a legend entry or a result row. Positive and negative drain branches are separate when both occur.
- **TLM** shows one length fit and a gate-bias sweep. Drag the gate slider or edit its value. **Selected VGS** limits rows to that gate and **VGS Sweep** lists all gates. Expand a group to inspect individual source sweeps.

Hover inside a plot. The marker snaps to the nearest finite sample on the active primary trace in screen coordinates. The card shows the measured voltage and current magnitudes, with gate leakage or local transconductance where available. On the square-root and logarithmic plots, current is reported in amperes. On TLM plots, read the length and width-normalized resistance or the gate voltage, contact resistance times width and intrinsic mobility. A dash means unavailable. Moving out of the frame or opening a menu dismisses the card.

![Gate-bias readout beside a TLM length fit](images/tlm.png)

Drag a blue boundary to resize a voltage interval or drag the shaded interior to pan it. Bounds snap to the sample grid. The live card follows the adjusted fit and reports its quality. Release to commit. **Esc** cancels a drag. Click a numeric bound to enter an exact voltage, then press **Enter**. A manual fit can still fail its physical checks. Double-click inside a reviewed window or choose **Reset** to return only that plot and branch to automatic fitting. For saved TLM length reviews, reset affects the selected gate.

## Extraction equations

The equations below use current magnitudes in A, bias in V, areal capacitance in F/cm² and a dimensionless width-to-length ratio. Convert the displayed capacitance by multiplying by $10^{-9}$. The mobility unit is cm²/(V·s).

### Transfer

Acquisition order determines the forward and reverse ramps. Let $I=|I_D|$, $G=C_{\mathrm{ox}} W/L$, and $p=+1$ for an increasing gate voltage toward the on state or $-1$ for a decreasing voltage.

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

**Swing and hysteresis.** The slope $s$ of $\log_{10} I$ against gate voltage gives $SS=1000/|s|$ mV/dec. Automatic selection searches contiguous intervals of at least four samples toward threshold and screens leakage using $I\ge 3|I_G|$ when available. The successive span and $R^2$ gates are 1 decade and 0.99, 0.5 and 0.98, then 0.3 and 0.90 with a warning. Hysteresis is the median reverse-minus-forward gate voltage at 31 matched log-current levels in the shared range. Discontinuities can prevent a valid comparison.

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

Select a device or an individual TLM input, then press **X** or click **Exclude**. The device retains its source rows and fit history. Its contributions disappear from Overall, rejected counts and TLM fits. Press **X** again or click **Include** to restore it. A TLM group is an aggregate. Expand it to choose the member to exclude. Save the session to keep this decision.

Overall compares the active cohort, family, condition and branch or gate. Repeats are averaged within each device before pooling. Counts are metric-specific. A device with one rejected parameter can still contribute to other metrics. The footer tags partially populated columns with `n=k` next to the mean.

$$
\bar{x}=\frac{1}{n}\sum_i x_i,\qquad
SD=\sqrt{\frac{\sum_i(x_i-\bar{x})^2}{n-1}}.
$$

| Scale | Examples | Additional spread |
| --- | --- | --- |
| Ratio | Linear, saturation and intrinsic mobility, SS, K, on current, contact resistance times width, sheet resistance | $100\,SD/\bar{x}$ in percent for a positive mean |
| Log | Off current and on/off ratio | $GSD=\exp(SD(\ln x))$ when every value is positive |
| Other | Threshold, turn-on voltage, hysteresis, reliability and Output parameters | Use mean and sample SD, without CoV or GSD |

The mean is arithmetic for every scale. A single valid device has no sample spread. **Copy** and **Ctrl+C** place all rows in the active table, including off-screen rows, on the Windows clipboard with condition, branch, status and Overall rows. Numeric values use round-trip precision in the column units. Missing values are blank. **Copied TSV** confirms success. Use the bundle for every family and the full review history.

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

## Batch extraction

Use a separate destination per run. Existing bundle files in that directory can be replaced. In Command Prompt, wait for the Windows executable before reading its status.

```bat
start /wait "" ParamEx.exe --extract "data\run 01" --out "reports\run 01"
set "rc=%ERRORLEVEL%"
echo ParamEx returned %rc%
```

Pass one or more measurement paths or a saved session in place of the input directory. To reproduce reviewed fits, use the saved session and its original inputs.

| Code | Meaning |
| --- | --- |
| 0 | Bundle written without failed metrics or analysis diagnostics. Review individual warning flags as needed. |
| 1 | Usage, loading or publication failed. Read standard error and check paths and permissions. |
| 2 | Bundle written with analysis diagnostics, absent or failed metrics, or an empty session. Inspect the exported records before accepting the run. |

`results.xlsx` contains Results, Summary and Diagnostics. Their CSV counterparts are `Results.csv`, `Summary.csv` and `Diagnostics.csv`. Summary has two header rows. `session.paramex` records the replay configuration. The CLI performs no interactive installation or update checks.

## Shortcuts

| Action | Keyboard or pointer |
| --- | --- |
| Open files or session / folder | Ctrl+O / Ctrl+Shift+O, or drop paths |
| Save / Save As / export bundle | Ctrl+S / Ctrl+Shift+S / Ctrl+E |
| Switch themes | T or the sun or moon button |
| Focus / restore plots | Z or the corner icon, Esc to restore |
| Resize / reset plots and results | Drag / double-click the divider |
| I–V / TLM | 1 / 2 in the workspace |
| Next / previous device or group | J / K or Down / Up |
| Forward / reverse | F / B, or click Both for comparison |
| Change Output or TLM gate | Click a legend entry or result row, step Output gate, drag TLM slider |
| Inspect / resize / pan | Hover sample / drag boundary / drag shaded band |
| Set exact bound / restore Auto | Click bound / double-click a manual window or use Reset |
| Include or exclude / copy table | X / Ctrl+C |
| Source actions | Right-click, Menu key or Shift+F10 |
| Commit / cancel | Enter / Esc in the editor. Esc also cancels a drag or dismisses a menu. |
| Scroll | Wheel over rail, notice, results or guide |
| Technical Guide | Press or click **?** to open the current view. Use **1–3** for **I–V**, **TLM** or **Reference**. I–V remembers the last subview. Select **Transfer** or **Output** in the header or press **1** again to switch. **←** / **→** cycle through all four pages. **Esc** closes the guide. |

[Back to the project](../README.md) · [Architecture and detailed contracts](../ARCHITECTURE.md)
