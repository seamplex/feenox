# OECD/NRC PSBT single-subchannel HEM benchmark

Nuclear Science NEA/NSC/DOC(2012)1__
OECD/NRC Benchmark Based on NUPEC PWR Sub-channel and Bundle Tests (PSBT)  
Volume I: Experimental Database and Final Problem Specifications  
June 2012  



## Files and reproduction

| File | Purpose |
|---|---|
| [psbt.fee](psbt.fee) | Full parameterized case 1.2223 input and physical balance diagnostics |
| [channel.geo](channel.geo) | Standalone vertical heated-channel mesh, with cell-count/orientation controls |
| [measured.dat](measured.dat) | Published void/quality references with exact source-table citations |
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

`tests/thermal_hydraulics.sh` invokes this same `check.sh`, so relocation
does not remove the benchmark from the existing regression suite.
Scripts also work from other working directories. The regression and
uncertainty scripts default to the repository's `src/feenox`; an explicit
executable argument or `FEENOX` environment variable overrides it.
The profile audit requires explicit executable and output-directory arguments.
They generate uniquely named temporary meshes and remove them on exit.
They do not overwrite the checked-in results.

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

The fixture's optional arguments after mesh, cell count and orientation
are **pressure multiplier, mass-flux multiplier, power multiplier and
inlet-temperature offset in K**, defaulting to `1 1 1 0`.
They perturb the physical boundary/source values, not the experimental
references or solver tolerances.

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
./src/feenox tests/oecd-nrc-psbt/psbt.fee "$mesh" 1024 1 1.01 1.015 0.99 '(0-1)'
./src/feenox tests/oecd-nrc-psbt/psbt.fee "$mesh" 1024 1 0.99 0.985 1.01 1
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

