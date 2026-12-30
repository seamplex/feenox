# OECD/NRC PSBT single-subchannel HEM benchmark

Nuclear Science NEA/NSC/DOC(2012)1__
OECD/NRC Benchmark Based on NUPEC PWR Sub-channel and Bundle Tests (PSBT)  
Volume I: Experimental Database and Final Problem Specifications  
June 2012  



## Files and reproduction

| File | Purpose |
|---|---|
| [psbt.fee](psbt.fee) | S1--S4 input with physical balance diagnostics; defaults to case 1.2223 |
| [channel.geo](channel.geo) | Standalone vertical heated-channel mesh, with cell-count/orientation controls |
| [measured.dat](measured.dat) | Published void/quality references with exact source-table citations |
| [cases.dat](cases.dat), [geometry.dat](geometry.dat) | All 126 S1--S4 operating conditions and their four geometries |
| [void-reference.dat](void-reference.dat) | All 43 published measured/recalculated void pairs from Volume II Table AI-1 |
| [sweep.sh](sweep.sh), [sweep-summary.awk](sweep-summary.awk) | S1--S4 sweep with targeted mesh refinement, explicit failure reporting and experimental comparisons |
| [check.sh](check.sh) | Nominal mesh/orientation and combined-input endpoint regressions |
| [uncertainty.sh](uncertainty.sh) | All 81 input combinations on both meshes |
| [summarize.awk](summarize.awk) | Ensemble shape, balance, monotonicity and mesh-correction checks; comparison ranges |
| [audit.fee](audit.fee), [audit.sh](audit.sh) | Pressure-location, friction, power and pressure probes, including full nodal profiles |
| [if97-audit.py](if97-audit.py) | Optional independent IF97 profile/energy and shared-pressure measurement calculations |
| [functions.sh](functions.sh) | Shared executable/dependency discovery and physical-output validation |
| [results/refinement.dat](results/refinement.dat) | Sixteen nominal/orientation and input-endpoint regression solves |
| [results/uncertainty.dat](results/uncertainty.dat) | All 162 combined-input solves, with physical errors |
| [results/uncertainty-summary.dat](results/uncertainty-summary.dat) | Checked ensemble ranges and refinement summary |
| [results/audit.dat](results/audit.dat) | Eight pressure-placement/friction/power/pressure scenarios |
| [results/profiles/](results/profiles/) | Complete nodal output for all eight audit scenarios |
| [results/if97-audit.dat](results/if97-audit.dat) | Independent property/energy and correlated measurement results |

FeenoX must be compiled with `thermal_hydraulics`; Gmsh, POSIX shell and
AWK are required. The Python `iapws` package is optional and is needed
only for the independent property audit (the recorded audit used version
1.5.4), not for the solver or default regression suite.
The [module-local property tests](../../src/pdes/thermal_hydraulics/tests/properties.c)
also retain independently evaluated PSBT states without a Python runtime
dependency.

Run the short regression and inspect the stored combined-input results:

```sh
./check.sh
awk -f summarize.awk results/uncertainty.dat
make -C ../../src check-thermal-hydraulics-properties
# Optional, with Python iapws installed:
python3 if97-audit.py results/profiles
```

`make check-th-extended` invokes this same `check.sh` through
`tests/thermal_hydraulics.sh`. The benchmark is not run by `make check`
or the minimal `make check-th` suite.
Scripts also work from other working directories. The regression and
uncertainty scripts default to the repository's `src/feenox`; an explicit
executable argument or `FEENOX` environment variable overrides it.
The profile audit requires explicit executable and output-directory arguments.
They generate uniquely named temporary meshes and remove them on exit.
Generated `results/` are ignored by Git and must be reproduced in a clean
checkout. The regression and uncertainty scripts write to standard output;
the audit and sweep scripts replace their generated files in the chosen
output directory.

To reproduce the full numerical study into a **new output directory**:

```sh
output=$(mktemp -d /tmp/feenox-psbt-results-XXXXXX)
sh tests/oecd-nrc-psbt/check.sh ./src/feenox > "$output/refinement.dat"
sh tests/oecd-nrc-psbt/uncertainty.sh ./src/feenox > "$output/uncertainty.dat"
awk -f tests/oecd-nrc-psbt/summarize.awk "$output/uncertainty.dat" > "$output/uncertainty-summary.dat"
mkdir "$output/profiles"
sh tests/oecd-nrc-psbt/audit.sh ./src/feenox "$output/profiles" > "$output/audit.dat"
python3 tests/oecd-nrc-psbt/if97-audit.py "$output/profiles" \
  --ensemble "$output/uncertainty.dat" > "$output/if97-audit.dat"
echo "$output"
```

The full ensemble is intentionally separate from the default regression:
the default checks retain its two extremal input combinations through
four refinement levels. The independent Python audit fails explicitly
if its package or profile inputs are missing; it is not silently skipped.
The reproduction directory contains the full nodal audit profiles,
which are also retained under `results/profiles/`, together with the
eight-scenario summary and independent comparison errors.
Original report PDFs, restricted experimental database files,
build logs and obsolete failed-research harnesses are not redistributed.

The extra audit arguments 8--10 of `psbt.fee` are the explicit Darcy
factor and the inlet/outlet hydraulic BC strings, defaulting to `0.02`,
`"p=pressure"` and `"mdot=(0-flow)"`. Only the historical outlet-pressure
audit changes these BC strings to `"mdot=flow"` and `"p=pressure"`.
`audit.fee` first prints the normal two diagnostic rows, then measurement
pressure/enthalpy, then nodal `x y z p h T rho quality void_fraction mdot`.
Audit output profiles are named for their scenarios, and rerunning into
the same output directory replaces those generated profiles.

The retained results were produced on 2026-12-28. They are numerical
outputs, **not additional experimental measurements or experimental pass
thresholds**. Definitions, assumptions and interpretations follow below.
The simplified [example input](../../examples/psbt-channel.fee) and its
[example documentation](../../examples/psbt-channel.yaml) introduce the
same nominal model without the regression/uncertainty machinery.

## Sweeping the S1--S4 steady-state single-subchannel tests

Volume I Tables 26--29 (printed pp. 55--58) list **126 runs**:
43 S1, 43 S2, 20 S3 and 20 S4. All are retained in `cases.dat`,
including unhighlighted cases without a published void reference.
`geometry.dat` transcribes Table 13 (p. 30):

| Assembly | Area [mm2] | Wetted perimeter [mm] | Heated perimeter [mm] |
|---|---:|---:|---:|
| S1 | 107.098 | 54.645 | 29.845 |
| S2 | 107.098 | 54.645 | 22.384 |
| S3 | 68.464 | 44.923 | 14.923 |
| S4 | 42.592 | 33.161 | 7.461 |

All four use the same 1.555 m vertical heated length and uniform power,
with void evaluated at 1.4 m. Area sets `mdot=G*A` and `q=Q/(A*L)`;
the wetted perimeter sets `D_h=4*A/P_w`. The heated perimeter records the
experimental geometry but is not used by the prescribed-total-power source.
In particular, S1 and S2 share area and wetted perimeter, not heating
conditions. No extra heater-count or quarter-rod multiplier is applied.
The same assumed, uncalibrated Darcy factor 0.02 is used for every run.
This is not a rod-bundle sweep: Table 25's series 5--8 and 5T--7T are
outside this single-channel study.

### Input interface

`psbt.fee` accepts the following positional arguments, using the units
of the published tables. **Arguments 4--7 now specify absolute operating
conditions, not the former multipliers/temperature shift.** The regression,
audit and uncertainty scripts translate their perturbations accordingly.

| Argument | Meaning | Default |
|---|---|---|
| 1 | Gmsh mesh | `channel.msh` |
| 2 | Number of cells | `64` |
| 3 | Element orientation sign | `1` |
| 4 | Inlet pressure [kgf/cm2 absolute] | `150.1` |
| 5 | Mass flux [1e6 kg/(m2 h)] | `10.91` |
| 6 | Total channel power [kW] | `69.8` |
| 7 | Inlet temperature [Celsius] | `319.6` |
| 8 | Explicit Darcy friction factor | `0.02` |
| 9 | Inlet hydraulic boundary condition | `"p=pressure"` |
| 10 | Outlet hydraulic boundary condition | `"mdot=(0-flow)"` |
| 11 | Flow area [mm2] | `107.098` |
| 12 | Wetted perimeter [mm] | `54.645` |
| 13 | Heated perimeter [mm] | `29.845` |

For example, after generating a 512-cell mesh, run S4 case 4.4456:

```sh
./src/feenox tests/oecd-nrc-psbt/psbt.fee "$mesh" 512 1 \
  100.5 5.02 15.2 289.0 0.02 'p=pressure' 'mdot=(0-flow)' \
  42.592 33.161 7.461 --snes_rtol=1e-11 --snes_atol=1e-11
```

### Reproduction and output

From the repository root:

```sh
mkdir -p tests/oecd-nrc-psbt/results/s1-s4
sh tests/oecd-nrc-psbt/sweep.sh ./src/feenox tests/oecd-nrc-psbt/results/s1-s4
# Inspect these even when sweep.sh returns nonzero:
cat tests/oecd-nrc-psbt/results/s1-s4/summary.dat
cat tests/oecd-nrc-psbt/results/s1-s4/comparison.dat
```

The default attempts all 126 runs at 512 and 1024 cells (252 initial
solves). Cases whose void correction exceeds 0.001 are refined individually
at 2048 and, if necessary, 4096 cells. An optional third argument selects
the initial coarse cell count; subsequent meshes double it, up to eight
times that count. Only the mesh changes: there is no automatic physical
parameter tuning, clipping of references or substitution of failed solutions.
Nonlinear relative/absolute tolerances are explicitly tightened to `1e-11`
to retain the original `1e-7` mass, full-power and normalized momentum
acceptance limits across the wider operating range. The Newton iteration
budget is 100; in the recorded sweep, run 1.6211 used 57 iterations on
the 4096-cell mesh, exceeding the default 50-iteration budget.

The output directory contains:

- `inputs.dat`: the joined conditions, geometry and available references;
- `<run>-<N>.out` and `.err`: unmodified solver output and error/validation logs;
- `runs.dat`: one status and diagnostic row for every attempted solve;
- `comparison.dat`: one row per case, the two latest cell counts and voids,
  their absolute difference, available measured/recalculated references
  and signed finest-grid residuals (`HEM-reference`). Final grid sizes can
  differ between cases and are recorded explicitly;
- `summary.dat`: per-series counts and bias, MAE, RMSE and maximum absolute
  residual, calculated only over successfully solved cases with references.
  Mesh warnings are still included in the comparison statistics and counted
  separately; these are not claimed to be mesh-independent predictions.

The summarizer independently checks the published-input energy increment
`mdot*(h_out-h_in)=Q` as well as output shape, bounds, pressure, balances,
duplicates and complete initial two-grid coverage. Zero quality/void is valid
for an equilibrium subcooled state, not a failed solve.
A final mesh correction above 0.001 absolute void is reported as
`mesh_warning`; a small correction alone does not establish convergence
order or bound the remaining discretization error. Any unsupported case,
numerical failure or mesh warning gives the script a nonzero exit status
**after** writing the complete comparison and summary. Missing references
and failed results are `NA`, never synthetic measurements or zero residuals.

Volume II Table AI-1 (printed p. 76) supplies void references for only
**43 cases**: 16 S1, 12 S2, 8 S3 and 7 S4. Five of those cases are among
the unsupported high-pressure runs discussed below. Published negative
recalculated voids are retained verbatim: they are results of the density
reduction, not physical negative HEM voids. The measured and recalculated
columns share experimental data and must not be treated as independent
measurements. The summary describes nominal discrepancies, not uncertainty
coverage or an experimental validation pass.

### Current property-domain limitation

Cases **1.1221--1.1223 and 2.1231--2.1233** have pressures above the current
HEM saturation ceiling, approximately 16.5292 MPa (the saturation pressure
at 623.15 K). Saturation above that temperature requires IF97 region 3,
which is not implemented. Both mesh attempts are retained as
`unsupported_properties` with the original error logs; they are not
silently omitted or approximated using lower-pressure properties.

### Recorded S1--S4 results (2026-12-30)

The study made **266 mesh/case attempts**: 252 initial attempts, 12
additional 2048-cell solves and two 4096-cell solves. There are 254
successful solves covering **120 distinct cases**; the remaining six
cases are the unsupported-pressure cases above, each attempted on both
initial meshes. There are no remaining numerical failures or mesh warnings.
The script nevertheless returns nonzero because those six cases are
unsupported; it does not claim that all 126 cases were solved.

Of the 120 supported cases, 108 finish at 1024 cells, ten at 2048 and two
at 4096. The largest final consecutive-grid void correction is
**0.0009659785**, for case 2.4444. Maximum normalized mass, full-power and
summed segment momentum errors over all successful solves are respectively
**0**, **3.69e-12** and **4.98e-9**. Independent IAPWS97 calculations
(`iapws` 1.5.4) check every successful run's entering enthalpy against the
published inlet pressure/temperature and its outlet enthalpy against
`h_in+Q/(G*A)`: maximum absolute discrepancies are **1.17e-6 J/kg** and
**5.36e-9 J/kg**, respectively.

There are **38 available experimental comparisons** within the supported
domain. Errors below use each case's finest calculated void; all entries
are absolute void fractions, not percentages:

| Assembly | Solved/listed | Compared | MAE measured | RMSE measured | MAE recalculated |
|---|---:|---:|---:|---:|---:|
| S1 | 40/43 | 14 | 0.0738843 | 0.0829948 | 0.0608843 |
| S2 | 40/43 | 9 | 0.0927217 | 0.1084109 | 0.0887217 |
| S3 | 20/20 | 8 | 0.0352927 | 0.0511123 | 0.0296677 |
| S4 | 20/20 | 7 | 0.0251106 | 0.0312077 | 0.0582352 |

These are not uniformly good experimental predictions despite satisfactory
numerical balances and small mesh corrections. The largest measured-void
discrepancy is case **1.4311**: HEM predicts **0.0162626** against measured
**0.215** and recalculated **0.201**. Across the complete supported sweep,
46 cases give zero equilibrium quality/void at the measurement plane.
The current model cannot represent subcooled boiling, slip or
cross-sectional thermal non-equilibrium, and its friction factor remains
an assumption. These limitations warrant investigation, but the
discrepancies do not uniquely identify any one missing closure.

Do not rank subchannel geometries from these aggregate errors: their
operating conditions and available-reference subsets differ. In particular,
using the density-recalculated reference does not always improve apparent
agreement (see S4). No combined input/measurement uncertainty analysis has
been performed for all 38 comparisons; the detailed sensitivity study below
still applies only to nominal case 1.2223.

## Specification and nominal numerical checks

[`psbt.fee`](psbt.fee)
adds an experimental comparison for OECD/NRC PSBT Phase I, Exercise 1,
Series 1 (typical central sub-channel S1), run **1.2223**. Sources are
*NEA/NSC/DOC(2012)1, Volume I: Experimental Database and Final Problem
Specifications*, Tables 12/13 (printed pp. 29/30) and Table 26 (p. 55),
and *NEA/NSC/R(2015)4, Volume II: Benchmark Results of Phase I: Void
Distribution*, Table 3.2.1-1 (p. 43) and Tables AI-1/AI-2 (pp. 76/77).
The [reference table](measured.dat) retains
the separately published measured and density-recalculated void values
and reported/recalculated equilibrium qualities;
it does not contain participant code predictions or digitized plot values.

The heated length is 1.555 m, flow area 107.098 mm2, heated perimeter
29.845 mm and wetted perimeter 54.645 mm; hydraulic diameter is
`4*A/P_w`. The pressure is 150.1 kgf/cm2 absolute (14.71978165 MPa),
mass flux `10.91e6` kg/(m2 h) (3030.555556 kg/(m2 s)), total heating
power 69.8 kW and entering temperature 319.6 Celsius (592.75 K).
Flow is upward with `g_z=-9.81` m/s2. Uniform volumetric heating deposits
the full tabulated power into the fluid. The fixture uses an **assumed,
uncalibrated** explicit Darcy factor `f=0.02`, as required by the current
HEM closure. Volume II, Appendix AV.1.2 (printed p. 179), identifies the
specified pressure as measured at the inlet and describes assigning it
to the outlet as a participant's approximation. The fixture therefore
prescribes pressure and incoming temperature at the inlet and outgoing
mass flow at the outlet. The friction factor is a modelling assumption,
not additional measured data. There are no fitted junction losses,
slip, subcooled-boiling or wall-temperature closures.

Generate a mesh and run the fixture from the repository root:

```sh
mesh=$(mktemp /tmp/feenox-psbt-XXXXXX.msh)
gmsh -v 0 -1 -setnumber N 512 \
  tests/oecd-nrc-psbt/channel.geo \
  -o "$mesh"
./src/feenox tests/oecd-nrc-psbt/psbt.fee "$mesh" 512
rm "$mesh"
```

The first output row contains `N`, normalized mass, full-power and summed
absolute segment momentum errors, and a density/phase bounds error.
The second contains measurement elevation, inlet/outlet pressure, incoming
stream/outlet enthalpy, and density, quality and void fraction at the
measurement elevation. The incoming stream enthalpy is reconstructed
before the heated inlet half-cell, consistently with the existing energy
verification. Off-grid measurement fields are interpolated at **1.4 m**,
not taken from the nearest mesh node.

Eight regression runs refine `N=64,128,256,512` in both element orientations
while retaining the experimental upward flow direction. Physical mass,
full-power and segment momentum checks retain `1e-7` limits. Successive
void corrections must shrink with ratios in `[0.35,0.8]`, and the finest
correction must be below **0.001 absolute void**. Both orientations must
agree to `1e-10*(1+abs(reference))`. Finest void is **0.2438248024**,
quality **0.04715183141**, and the finest void correction is
**0.00084318366**. Every grid retains the `1e-7` mass, energy and
normalized momentum limits and density/phase bounds.

Table AI-1 reports void **0.311 measured** and **0.296 recalculated**;
Table AI-2 reports equilibrium quality **0.040** and **0.046**, respectively.
The runner prints signed HEM differences from all four references.
The finest void differences are **-0.0671752** and **-0.0521752**:
numerical refinement does not remove this discrepancy. Section 2.3.1 of
Volume II explains that the reported measured voids were derived from
density and were inconsistent with recalculation using saturation
densities. Both columns are retained explicitly, without choosing the one
that makes HEM look better. Experimental agreement is **not** used as a
numerical pass criterion and is **not established** by this benchmark.
This is a numerically verified experimental comparison, not proof that
equilibrium/no-slip HEM reproduces PSBT.

The PSBT input/property audit gives the following additional checks:

- **Power:** Volume II, Section 2.3.2 (printed p. 34), explicitly gives
  `h(z)=h_in+(z/L)*Q/(A*G)` for the uniform single sub-channel. Thus the
  69.8 kW is the total channel power, without another quarter-rod factor.
  At 1.4 m, deposited power is 62842.44373 W and mass flow is
  0.3245664389 kg/s. Volume I, Section 3.4 (p. 51), says heat-loss data
  are unavailable and suggests an adiabatic condition. With independent
  IF97 inlet enthalpy 1451921.92745 J/kg, the continuum measurement
  enthalpy is 1645541.58802 J/kg. The 512-cell solution gives
  1645751.60376 J/kg, exactly the expected 210.015745 J/kg heated
  inlet half-cell offset to within `1e-5` J/kg.
- **Pressure:** Correcting the initial outlet-pressure approximation raises
  the 512-cell void from 0.2354278863 to 0.2438248024; it does not close
  the experimental gap. The corrected solution's measurement pressure
  is 14.67913327 MPa and outlet pressure is 14.67275416 MPa, below the
  14.71978165 MPa inlet pressure. No gauge-pressure offset is added:
  Volume I Table 26 explicitly specifies absolute pressure.
- **Measurements:** Void is derived from gamma-ray density measurements,
  not directly measured vapor mass-flow quality. The published equilibrium
  quality is not an independent measurement of the true vapor mass fraction
  in a thermally non-equilibrium flow. Volume II Table 2.2.3-1 (p. 31)
  lists process accuracies of 1% pressure, 1.5% flow, 1% power and
  1 Celsius temperature, and an initial CT void accuracy of 3% void.
  Section 2.3.3 (p. 38) discusses masking/registration effects and a
  suggested total uncertainty of 6.2% void. That discussion is not a
  case-specific confidence interval or a license to enlarge regression
  tolerances. The two published void references remain distinct.
- **IF97:** An independent local comparison using Python `iapws` 1.5.4
  (`IAPWS97`) checks all 513 nodes of both pressure-placement solutions.
  Maximum temperature difference is below `5e-12` K, relative density
  difference below `3e-13`, quality difference below `6e-14` and void
  difference below `3e-13`. At the off-grid measurement point, interpolating
  the void rather than re-evaluating the EOS at interpolated pressure/
  enthalpy changes void by only about `1.1e-7`.
  Independent inlet, saturation and mixture reference values at PSBT
  pressure are retained in the module-local
  [property tests](../../src/pdes/thermal_hydraulics/tests/properties.c),
  run with `make -C src check-thermal-hydraulics-properties`; Python is
  not a test/build dependency. The independent isobaric energy reference
  gives quality 0.04550645006 and homogeneous void 0.23603677396.
  These are specific independent numerical property checks, not a claim
  of general experimental EOS validation.

One-at-a-time 512-cell sensitivity probes retain inlet pressure placement:
`f=0.01/0.04` gives void `0.241550/0.248359`, power `-1%/+1%` gives
`0.235943/0.251577`, and inlet pressure `-1%/+1%` gives
`0.269573/0.217062`. No parameters are fitted or experimental references
changed. These one-at-a-time probes motivate the combined input-range
analysis below, which also includes inlet-temperature and flow uncertainties.
There is no evidence here of a power-unit or IF97 implementation error.
The remaining void mismatch warrants investigation of measurement
uncertainty and non-equilibrium/slip assumptions; it cannot yet be
uniquely attributed to one closure.

## Combined input and measurement uncertainty

The uncertainty runner converts its pressure, mass-flux and power
multipliers and inlet-temperature offsets into the absolute conditions
accepted by `psbt.fee`. It perturbs physical boundary/source values, not
the experimental references or solver tolerances.

The combined input study uses Volume II Table 2.2.3-1's process accuracies
as exploratory plus/minus ranges:

| Input | Sampled levels |
|---|---|
| Inlet pressure | nominal times `0.99, 1, 1.01` |
| Mass flux | nominal times `0.985, 1, 1.015` |
| Total power | nominal times `0.99, 1, 1.01` |
| Inlet temperature | nominal plus `-1, 0, 1` K |

All **81 combinations** were solved at both **512 and 1024 cells**, with
the same upward flow, geometry, `f=0.02` and unmodified physical checks.
This is a sampled input-box sensitivity envelope, **not a probability
distribution or confidence interval**. The report does not supply enough
information about process-input distributions or correlations to assign a
joint coverage probability. Sampling all combinations does not assume
statistical independence; it allows every combination without asserting
that the extreme combinations are likely or jointly attainable.

| Cells | Nominal void | Smallest sampled void | Largest sampled void |
|---|---:|---:|---:|
| 512 | 0.2438248024 | 0.1687320360 | 0.3103523068 |
| 1024 | 0.2434012101 | 0.1682544830 | 0.3099743896 |

All 162 solves pass the original `1e-7` mass, full-power and normalized
segment momentum limits and density/phase bounds. The largest
512-to-1024 void correction across all 81 combinations is
**0.000477553**, below 0.001. At all 432 sampled adjacent grid edges
across both meshes, void decreases with pressure/mass flux and increases
with power/inlet temperature. These sampled monotonic trends do not
constitute a mathematical bound on every unsampled interior state.

The minimum occurs at `p=+1%, G=+1.5%, Q=-1%, T=-1 K`; the maximum
at `p=-1%, G=-1.5%, Q=+1%, T=+1 K`. Both endpoints are retained as
four-grid `N=128,256,512,1024` regression cases, with the same shrinking
correction and 0.001 finest-correction requirements as the nominal case.
For example, after generating the vertical 1.555 m mesh as above with
`N=1024`, reproduce these endpoints with:

```sh
./src/feenox tests/oecd-nrc-psbt/psbt.fee "$mesh" 1024 1 \
  '150.1*1.01' '10.91*1.015' '69.8*0.99' '319.6-1'
./src/feenox tests/oecd-nrc-psbt/psbt.fee "$mesh" 1024 1 \
  '150.1*0.99' '10.91*0.985' '69.8*1.01' '319.6+1'
```

Changing one input at a time at 1024 cells gives:

| Input change | Void at negative change | Void at positive change |
|---|---:|---:|
| Pressure -1% / +1% | 0.269169 | 0.216618 |
| Mass flux -1.5% / +1.5% | 0.254998 | 0.231869 |
| Power -1% / +1% | 0.235517 | 0.251156 |
| Inlet temperature -1 K / +1 K | 0.217857 | 0.267824 |

Temperature and pressure are the largest of these input sensitivities.
The responses are nonlinear; the combined range is calculated from
simultaneous solves, not from adding individual shifts.

**What "recalculated 0.296" means.** Section 2.3.1 applies

```text
alpha_recalculated = (rho_f(p) - rho_measured)/(rho_f(p) - rho_g(p))
```

to the measured mixture density, with liquid and vapor densities at
saturation. It is a different reduction of the **same density data**,
not a second experiment, a participant code prediction, or an exact
ground truth. The published original value is 0.311; the study's
density-recalculated value is 0.296. The two must not be averaged as
independent measurements or have their separation treated as another
independent random error. The original raw density and its complete
calibration history are not supplied by these tabulated void values.

**Measurement comparison.** Table 2.2.3-2 (printed p. 32) explicitly
labels the initial CT uncertainty as **1 sigma**, with **0.030 absolute
void** (three percentage points, not 3% of 0.311), at a reference
mixture density of 500 kg/m3. Applying that quoted magnitude around
0.311 gives an illustrative measurement band **[0.281, 0.341]**.
The 1024-cell sampled input envelope overlaps it over
**[0.281, 0.309974]**, although nominal HEM (0.243401) is outside.
The quoted measurement uncertainty is not a hard bound and its
reference-density qualification precludes claiming a case-specific
confidence interval. No joint statistical significance follows from
overlapping this band with an input box of unspecified probability.

The fixed density-recalculated reference **0.296** also lies inside the
sampled input envelope. However, the recalculation itself depends on
pressure, so treating it as independent of the perturbed pressure would
be inconsistent. As a sensitivity check, combining nominal IF97
saturation densities with the rounded 0.296 implies a mixture density of
approximately **456.215651 kg/m3**. Holding that inferred density fixed
and reprocessing it at the **same perturbed inlet pressure** used by the
solver gives recalculated references **0.298735, 0.296000, 0.293211**
at pressure multipliers **0.99, 1, 1.01**, respectively.
The paired HEM-minus-reference range across all 81 cases is
**[-0.124957, +0.011240]**, still crossing zero.

Table 2.2.3-2 also lists CT density error below 15 kg/m3. An illustrative
additional **plus/minus 15 kg/m3** perturbation of that inferred density,
with pressure still shared, gives paired residuals
**[-0.154337, +0.040158]**. This is a separate density-based sensitivity,
not a reconstruction of the unavailable raw-data covariance. Do **not**
also add the 0.030 void allowance to it: those describe the same
measurement pathway. Similarly, the 6.2 percentage-point discussion in
Section 2.3.3 is not an extra independent Gaussian term. Its described
masking mechanism loses near-wall void, which can make true void
**higher**, not provide a justified downward correction to make HEM fit.

**Conclusion:** the nominal discrepancy remains, but simultaneous input
variations within the quoted process accuracies and the published
measurement uncertainty can produce overlapping ranges. This prevents
attributing the nominal gap uniquely to HEM's closures; it does not
establish experimental validation. No parameter was calibrated and no
experimental-agreement acceptance threshold was added. A probabilistic
uncertainty analysis would require process error distributions,
correlations, the original density/calibration data and a defensible
case-specific treatment of systematic measurement effects. Uncertainty
in the assumed friction closure, geometry and other model-form errors
is not included in this four-input study.

