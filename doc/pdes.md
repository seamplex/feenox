 * [`laplace`](https://github.com/seamplex/feenox/tree/main/src/pdes/laplace)
 * [`thermal`](https://github.com/seamplex/feenox/tree/main/src/pdes/thermal)
 * [`mechanical`](https://github.com/seamplex/feenox/tree/main/src/pdes/mechanical)
 * [`modal`](https://github.com/seamplex/feenox/tree/main/src/pdes/modal)
 * [`neutron_diffusion`](https://github.com/seamplex/feenox/tree/main/src/pdes/neutron_diffusion)
 * [`neutron_sn`](https://github.com/seamplex/feenox/tree/main/src/pdes/neutron_sn)
 * [`thermal_hydraulics`](https://github.com/seamplex/feenox/tree/main/src/pdes/thermal_hydraulics)

## Thermal-hydraulics: thermodynamic foundation for HEM

The default model remains single-phase IF97 region-1 liquid water with nodal
pressure and temperature unknowns. Opt-in `TWO_PHASE_MODEL HEM` instead uses
pressure and specific enthalpy in the restricted solver described below.
Pipe mass flows and nodal mass and internal-energy inventories retain their
existing balance equations. HEM transients use a fixed enthalpy origin in the
stored energy coordinate, without changing physical enthalpy or energy.

The internal fluid interface in
[`thermal_hydraulics.h`](../src/pdes/thermal_hydraulics/thermal_hydraulics.h)
evaluates a complete thermodynamic state through `state_pT(p,T)`, returning
pressure (Pa), temperature (K), density (kg/m^3) and specific enthalpy (J/kg).
Initialization, residuals, entering boundary streams and result fields use this
same interface. Transport properties and the density-to-temperature inverse
remain separate callbacks. The IF97 state evaluator uses the existing property
functions, without changing their formulas, validity warnings or error handling.

### HEM property interface

The fluid also provides checked `saturation(p, &saturation)` and
`state_ph(p, h, &state)` callbacks. These are internal property interfaces, not
input keywords. The opt-in HEM solver uses `state_ph` for its nodal states.

`saturation` returns liquid and vapor states at the same pressure and saturation
temperature, using IF97 regions 1, 2 and 4.
`state_ph` returns a `th_hem_state_t`: the thermodynamic state, vapor mass
fraction `quality`, vapor volume fraction `void_fraction`, and specific internal
energy `u` (J/kg). It assumes thermal and mechanical equilibrium and equal
phase velocities (no slip). Inside the saturation dome, with saturated-liquid
and saturated-vapor subscripts `f` and `g`, the closures are

```text
x     = (h - h_f)/(h_g - h_f)
v     = (1 - x)/rho_f + x/rho_g
rho   = 1/v
alpha = (x/rho_g)/v
u     = h - p/rho
T     = T_sat(p)
```

At `h_f` and `h_g`, quality and void fraction are respectively zero and one.
Below `h_f`, the evaluator inverts the region-1 liquid enthalpy; above `h_g`,
it inverts the region-2 vapor enthalpy. Bisection stays on the selected stable
branch and requires an enthalpy residual no larger than `1e-7` J/kg.
The single-phase fractions remain zero or one, but temperature and density
follow the actual enthalpy rather than being clipped to saturation.

The checked HEM domain is deliberately limited to

 * `p_sat(273.15 K) <= p <= p_sat(623.15 K)`, approximately
   611.213 Pa to 16.5292 MPa;
 * liquid temperatures from 273.15 K to `T_sat(p)`;
 * vapor temperatures from `T_sat(p)` to 1073.15 K;
 * all equilibrium qualities between saturated liquid and saturated vapor.

The lower saturation endpoint uses IF97's permitted extrapolation to 273.15 K.
Region 3, the critical region, supercritical states and region 5 are not
implemented. Unsupported pressure/enthalpy, non-finite inputs, null output
pointers and inversion failure return `FEENOX_ERROR` and push a diagnostic
through FeenoX's normal error mechanism; output states remain untouched on
failure. The existing unchecked liquid `state_pT` retains its original
behavior. The separate low-level `thermal_hydraulics_if97_vapor_state_pT`
evaluates region 2; its caller must supply a valid region-2 pressure/temperature.

Two-phase entering boundary states, mixture transport/friction and boiling heat
transfer remain subsequent increments. No two-phase transport coefficients or
mixture heat capacity are inferred from the existing liquid correlations.

### Opt-in steady pressure-enthalpy solver

Select HEM in the first `PROBLEM` declaration:

```fee
PROBLEM thermal_hydraulics TWO_PHASE_MODEL HEM MESH pipe.msh
MATERIAL pipe A=0.01 D_h=0.1 f=0.02 q=1.3e7
BC inlet h=4e5 mdot=0.1
BC outlet p=1e6
SOLVE_PROBLEM
```

In this formulation, `p` and `h` are primary nodal fields, while `T`, `rho`,
`quality` and `void_fraction` come from the pressure-enthalpy property evaluator.
`v` and `mdot` retain their existing meanings. `WRITE_RESULTS` includes the
derived temperature and phase fractions; `temperature` and `enthalpy` remain
aliases for `T` and `h`. Without model selection, the original primary fields,
outputs and solver behavior are unchanged.

The current solver intentionally supports only:

 * steady or transient pipes with ideal branching, mixing and splitting connections,
   without configured point components;
 * a finite positive prescribed Darcy factor `f` on every element, avoiding
   an implicit choice of mixture viscosity or two-phase friction correlation;
 * endpoint pressure and flow boundaries (`p`, `mdot` or `v`), with existing
   `T` or `rho` conditions specifying subcooled-liquid entering streams, or `h`
   (J/kg) specifying liquid, equilibrium-mixture or vapor entering streams;
 * prescribed volumetric power `q` (W/m³) and wall heat flux `q_wall` (W/m²),
   positive for heating and negative for cooling; the sources add, and
   `q_wall` uses `P_h` (m), defaulting to `4*A/D_h`;
 * the checked property pressure domain documented above.

Heat structures, pumps, configured junctions (including point
material junction models), stagnation conditions, wall temperature `T_wall`
and heat-transfer coefficient `h_wall` are rejected explicitly. There is no
implicit boiling/condensation heat-transfer correlation or quality boundary
keyword. This is discrete pipe verification, not two-phase network validation.

Ideal connections are ordinary shared mesh nodes, with a single pressure,
enthalpy and equilibrium state. The existing nodal balances sum all incident
mass flows and upwind incoming enthalpy fluxes. There is no separate tee loss,
slip or phase-separation model: outgoing streams carry the same mixed nodal
enthalpy. Half of every incident segment's heat and volume belongs to the
connection. Boundary conditions remain restricted to pipe endpoints; do not
put `h`, pressure or flow conditions on the connection itself.

For HEM branching with two or more static-pressure endpoints at different
pressures, a linear resistive pressure-network solve seeds all driven paths,
including split/rejoin loops. Conductance is `1/sqrt(R*dp_span)`, with Darcy
resistance `R` evaluated at the guessed densities and `dp_span` the prescribed
pressure range. Prescribed flow endpoints supply the linear mass-balance
right-hand side. With only one pressure endpoint, the existing spanning-tree
seed accumulates prescribed endpoint inflows toward it; non-tree edges start
at zero. Both seeds respect element orientations and only initialize Newton:
the full nonlinear momentum and energy balances determine the solved flows.
The linear pressure profile also initializes nodal pressure unless an explicit
`p_guess` is provided.
The default single-phase guess and balances are unchanged.

Boundary `h` is specific **static** enthalpy at the local pressure, not a nodal
Dirichlet constraint or a stagnation quantity. Only entering flow carries the
prescribed value; outgoing flow carries the solved nodal enthalpy. The inlet
half control volume receives its share of heating, so even the inlet nodal
enthalpy can differ from the prescribed stream enthalpy. With `h` and `v`,
mass flow uses the entering-stream density at `(p,h_bc)`, not the heated
nodal density. Do not combine `h` with `T`, `rho`, `p0` or `T0`; `h` requires HEM.

Existing `p_guess` and `T_guess` functions still specify pressure and temperature;
an explicit `T_guess` converts a valid subcooled-liquid `(p,T)` state to `(p,h)`.
Alternatively, HEM accepts `h_guess(x,y,z)` in J/kg, mutually exclusive with
`T_guess`. Without either thermal guess, prescribed boundary enthalpies are
averaged when available; otherwise the existing temperature guess is used.
Boundary temperatures/densities must also identify a supported subcooled-liquid
state. Invalid input or initial states give explicit diagnostics. Invalid
pressure-enthalpy Newton trial states are reported through PETSc SNES function
domain errors, allowing the line search to reduce the step. Their temporary
property diagnostics are removed from the error stack; terminal nonlinear
failure is still reported through the standard solver diagnostic.

[`thermal-hydraulics-hem.fee`](../tests/thermal-hydraulics-hem.fee), driven by
[`thermal_hydraulics.sh`](../tests/thermal_hydraulics.sh), compares all nodal
`p,T,h,rho,mdot,v` values against the default solver. Twelve cases cover forward
and reverse flow, temperature/density and velocity/mass-flow boundaries,
several subcooled states, prescribed heating and non-default initial guesses. Each value must agree
within `1e-9*(1+abs(reference))`. Additional tests assert explicit unsupported-input
diagnostics, nonlinear rejection of out-of-domain trial states, zero phase
fractions and the expected result-field names.

[`thermal-hydraulics-hem-heated.fee`](../tests/thermal-hydraulics-hem-heated.fee)
checks boiling from subcooled liquid through the dome into superheated vapor,
and cooling through both reverse transitions, in both flow directions.
Volumetric, wall-flux and combined sources are covered, along with adiabatic
liquid and vapor streams. The sum of normalized errors must stay below `1e-7`:
all nodal enthalpies follow the prescribed discrete heating profile, every
pipe carries the specified mass flow, the pressure drop includes Darcy friction
and density-change acceleration, and the full stream-to-outlet enthalpy rise
balances the full pipe power, including the heated inlet half-cell.
Endpoint phase fractions and the presence of mixture nodes are also required.
[`thermal-hydraulics-hem-velocity.fee`](../tests/thermal-hydraulics-hem-velocity.fee)
checks mixture-stream velocity using an independent unheated state at the
solved inlet pressure (relative mass-flow tolerance `1e-8`), and verifies that a
different outgoing `h` does not constrain the energy solution. Pressure-inlet
cases also verify `h` with a prescribed negative outgoing mass flow in both
directions; their initial flow seed is taken from the outgoing flow when no
positive inflow is prescribed.

[`thermal-hydraulics-hem-refinement.fee`](../tests/thermal-hydraulics-hem-refinement.fee)
reuses the heated-pipe conservation checks on 20, 40, 80, 160 and 320 elements,
for heating and cooling in both flow directions. Besides discrete conservation
below `1e-7`, it checks convergence of the signed streamwise pressure drop and
both phase-transition locations. Locations are extrapolated from the nearest
two **unclipped mixture** qualities at each edge of the dome, measured from
the entering endpoint.

Successive grid differences must retain their sign and shrink by a factor
between `0.35` and `0.7` (approximately first order). The last pressure-drop
change must be below 1% of the finest value, and each transition-location
change below 0.01 m. The maximum enthalpy error relative to the continuum
profile `h_in + q*A*s/mdot`, normalized by the full enthalpy rise, must agree
with `1/(2*N)` within `1e-8`: the discrete inlet half-cell causes a first-order
offset which vanishes under refinement. The outlet still satisfies the exact
full-power balance.

These are self-convergence and continuum-energy checks, not an independent
pressure/phase benchmark or experimental validation. In the current cases the
320-element pressure correction is below 0.1 Pa and the transition correction
is about 0.003125 m. Meshes are generated in a temporary file and cleaned up
by the test runner.

[`thermal-hydraulics-hem-benchmark.fee`](../tests/thermal-hydraulics-hem-benchmark.fee)
adds an independent analytic energy/saturation-onset reference for a 2 m
heated channel. Entering pressure is 1 MPa, entering enthalpy 400 kJ/kg,
mass flow 0.01 kg/s, area 0.01 m2 and volumetric heating 250000 W/m3.
The continuum balance gives `h(s)=400000+250000*s` J/kg, outlet enthalpy
900 kJ/kg and total power 5000 W. The independently tabulated IF97
liquid endpoint `h_f=762682.84433541063` J/kg predicts boiling onset
at 1.45073137734 m from the entering endpoint. The pressure variation
is only about 0.014 Pa; every grid must stay within 1 Pa of the prescribed
pressure, bounding the isobaric-reference approximation.

Sixteen runs refine `N=16,32,64,128` in both physical flow directions
and both element orientations. Onset is extrapolated from the first two
unclipped mixture qualities, not read from the first clipped mesh node.
The maximum continuum enthalpy error and absolute onset error must
each shrink with ratios in `[0.49,0.51]`; finest errors must be below
2000 J/kg and 0.008 m. Measured finest errors are 1953.12504 J/kg and
0.00781250035 m. These expose the first-order heated inlet half-cell
offset rather than hiding it in a discrete reference.
Every grid also checks the full-power balance and mass flow at `1e-7`,
summed absolute segment momentum residuals normalized by 1000 Pa at
`1e-7`, positive density and liquid-to-mixture endpoint states.
This is analytic verification of energy transport and saturation onset;
it is not an independent EOS or pressure-drop benchmark, nor experimental
HEM validation. Independent benchmark validation of the broader model
remains open.

[`thermal-hydraulics-hem-momentum.fee`](../tests/thermal-hydraulics-hem-momentum.fee)
checks a finite-pressure-drop adiabatic mixture channel against a separately
integrated continuum momentum reference. The 2 m channel has entering
pressure 1 MPa, constant enthalpy 1.5 MJ/kg, area 0.01 m2, diameter 0.1 m
and Darcy factor 0.02; prescribed flows are 5 and 15 kg/s.
With mass flux `G=mdot/A` and `v(p)=1/rho(p,h)`, the independent balance is
`(1+G^2*dv/dp)*dp/ds = -f*G^2*v/(2*D)`. Integration in pressure gives

```text
s = 2*D/(f*G^2) * [integral(p,p_in,rho(P,h)*dP)
                   - G^2*log(rho(p_in,h)/rho(p,h))]
```

The module-local reference program
[`momentum.c`](../src/pdes/thermal_hydraulics/tests/momentum.c) uses GSL
quadrature and bounded scalar inversion, without the pipe residual or
Jacobian. It reuses the checked IF97 density closure: this is independent
momentum integration, not independent EOS validation.
The checked-in [pressure table](../tests/thermal-hydraulics-hem-momentum.dat)
contains 65 common stations. Regenerate it from the repository root with
`make -C src pdes/thermal_hydraulics/tests/momentum`, followed by
`./src/pdes/thermal_hydraulics/tests/momentum --generate > tests/thermal-hydraulics-hem-momentum.dat`.
`make -C src check-thermal-hydraulics-momentum` validates the table to
`1e-8` Pa using a different quadrature rule (31 rather than 61 points).
At 15 kg/s, omitting acceleration raises the reference outlet pressure
by 7895.71 Pa, so the test is not a constant-density/friction-only limit.

Thirty-two solver runs refine `N=8,16,32,64` in both flow directions and
element orientations. Maximum whole-profile and outlet pressure errors
must shrink with ratios in `[0.2,0.3]`, approximately second order, and
finish below 0.001 Pa. Finest errors are about `1.97e-7` Pa at 5 kg/s
and below `4.46e-4` Pa at 15 kg/s. Every grid retains `1e-7` mass-flow,
adiabatic-enthalpy and normalized segment momentum checks, positive density,
mixture states and monotonically decreasing streamwise pressure.
This fixture tightens SNES absolute/relative tolerances to `1e-12`, as in
the existing pressure-driven test, to resolve the small spatial errors;
production solver defaults and physical acceptance limits are unchanged.

[`thermal-hydraulics-hem-psbt.fee`](../tests/thermal-hydraulics-hem-psbt.fee)
adds an experimental comparison for OECD/NRC PSBT Phase I, Exercise 1,
Series 1 (typical central sub-channel S1), run **1.2223**. Sources are
*NEA/NSC/DOC(2012)1, Volume I: Experimental Database and Final Problem
Specifications*, Tables 12/13 (printed pp. 29/30) and Table 26 (p. 55),
and *NEA/NSC/R(2015)4, Volume II: Benchmark Results of Phase I: Void
Distribution*, Table 3.2.1-1 (p. 43) and Tables AI-1/AI-2 (pp. 76/77).
The [reference table](../tests/thermal-hydraulics-hem-psbt.dat) retains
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
gmsh -v 0 -1 -setnumber N 512 -setnumber PipeLength 1.555 \
  -setnumber Vertical 1 tests/thermal-hydraulics-hem-heated.geo \
  -o "$mesh"
./src/feenox tests/thermal-hydraulics-hem-psbt.fee "$mesh" 512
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
  [property tests](../src/pdes/thermal_hydraulics/tests/properties.c),
  run with `make -C src check-thermal-hydraulics-properties`; Python is
  not a test/build dependency. The independent isobaric energy reference
  gives quality 0.04550645006 and homogeneous void 0.23603677396.
  These are specific independent numerical property checks, not a claim
  of general experimental EOS validation.

One-at-a-time 512-cell sensitivity probes retain inlet pressure placement:
`f=0.01/0.04` gives void `0.241550/0.248359`, power `-1%/+1%` gives
`0.235943/0.251577`, and inlet pressure `-1%/+1%` gives
`0.269573/0.217062`. No parameters are fitted or experimental references
changed. These probes are not a combined uncertainty analysis: such an
analysis would also need inlet-temperature and flow uncertainties.
There is no evidence here of a power-unit or IF97 implementation error.
The remaining void mismatch warrants investigation of measurement
uncertainty and non-equilibrium/slip assumptions; it cannot yet be
uniquely attributed to one closure.

[`thermal-hydraulics-hem-saturation.fee`](../tests/thermal-hydraulics-hem-saturation.fee)
verifies solver-level saturated-liquid/vapor and near-endpoint entering states,
with qualities `0`, `1e-8`, `1-1e-8` and `1`, in both flow directions.
The entering endpoint prescribes `p=1e6` and `h`; the other endpoint prescribes
outgoing mass flow. Fixing the entering pressure avoids confusing a pressure
shift with an inlet phase-limit error.

At 1 MPa the checked IF97 saturation references are `T_sat=453.03563239146661`
K, `h_f=762682.84433541063` J/kg and `h_g=2777119.5376846618` J/kg.
These regression values complement, rather than replace, the published
property reference tests. The solver tests check inlet temperature, homogeneous
density and void fraction against the saturation pair, and inlet quality with
absolute tolerance `1e-11` so that clipping a `1e-8` mixture to a pure phase
cannot pass. They also test enthalpies 1 J/kg on either side of both saturation
endpoints, and positive/negative heat sources starting from either endpoint.
The heated inlet half-cell is included in the expected state; outside the dome
the inlet temperature must lie on the correct side of saturation.
Every case retains the discrete mass, momentum and full-power checks, with
the combined normalized error below `1e-7`, and bounds on density and fractions.

The heated-pipe geometry also supports vertical orientation. Eight additional
cases cover upward/downward boiling and condensation, and adiabatic liquid
and vapor, with `g_z=-9.81` m/s². The independent pressure balance sums
Darcy friction, density-change acceleration and
`9.81*rho_mean*dz`, and checks each segment as well as the overall pressure
difference. Mass and the existing static-enthalpy/source energy balance are
checked as in the horizontal cases; no new potential/kinetic-energy or
heat-transfer model is introduced. The combined normalized error must remain
below `1e-7`. Vertical meshes are temporary and cleaned up by the runner.

[`thermal-hydraulics-hem-branching.fee`](../tests/thermal-hydraulics-hem-branching.fee)
checks ideal two-inlet mixing and one-inlet splitting on a tee. Thirty cases
cover liquid, mixture and vapor streams, liquid/vapor mixing into a mixture,
positive/negative heat sources and independently reversed branch/main element
orientations. Each case checks all stream mass flows, the tee's heat-weighted
mixed enthalpy, the full network energy balance and each segment's friction
and acceleration pressure drop. The combined normalized error must stay below
`1e-7`. Mixture quality and void fraction are also compared with the 1 MPa
saturation pair within `1e-4`, allowing for the tee's small pressure offset;
pure-phase cases require zero/one fractions.

`mdot` output at a connection remains the signed average of incident pipe
flows, **not** its net inflow or an outgoing stream flow. The tests account
for that convention and check individual streams away from the tee.
Additional rejection tests retain the endpoint-only boundary and
configured-junction restrictions. Oriented meshes are temporary and cleaned
up by the runner.

[`thermal-hydraulics-hem-parallel.fee`](../tests/thermal-hydraulics-hem-parallel.fee)
verifies a pressure-driven pipe that splits into two parallel paths and
rejoins, with no prescribed mass flow. Forty-two cases cover liquid, mixture and
vapor, symmetric branches, a fourfold branch-resistance difference, unequal
positive/negative heating, reversed physical flow and reversed selected
elements, including an explicit pressure-guess override. The combined normalized error must stay below `1e-7` for stream
mass conservation, every segment's Darcy/acceleration momentum balance,
equal summed path pressure drops, full-network energy conservation and both
connection energy balances. Split and rejoin heating includes all incident
half-cells.

For adiabatic paths, the branch-flow ratio must agree with the square root
of the inverse resistance ratio within `1e-4` relative error. An independent
constant-density series/parallel Darcy calculation, using the 1 MPa
saturation pair, checks total mixture flow within `1e-4`. Unequally heated
paths must deliver distinct entering enthalpies at the rejoin; for equal
friction, the hotter branch must carry less flow. Full nodal pressure,
enthalpy, density and quality, and the solved branch flows, must be
orientation-independent within `1e-8*(1+abs(reference))`.

These are steady ideal-network verification cases, not experimental
validation or proof of a unique solution for arbitrary boiling networks.
The tests use tight residual and step tolerances (`snes_atol=snes_rtol=1e-12`,
`snes_stol=1e-14`) so a small global Newton step cannot mask the small
20 Pa driving-pressure momentum error. Transient split/rejoin checks are
described below. Configured junction losses, phase separation and critical-flow
modeling remain outside this increment.

[`thermal-hydraulics-hem-pressure.fee`](../tests/thermal-hydraulics-hem-pressure.fee)
prescribes static pressures at both pipe endpoints and entering enthalpy,
without prescribing velocity or mass flow. Liquid, mixture and vapor cases,
including prescribed heating/cooling, run in both flow directions and with
reversed elements. Each case checks endpoint pressures, uniform signed mass
flow, the full stream-to-outlet energy balance and the discrete heating profile.
The solved mass flow must also agree with
`sqrt(dp/(C_f+C_a))`, where `C_f` sums the Darcy coefficients using segment
mean densities and `C_a=(1/rho_out-1/rho_in)/A^2` accounts for acceleration.
The combined normalized error must remain below `1e-7`.

For an adiabatic mixture at a small pressure difference, an independent
constant-density Darcy estimate uses the 1 MPa saturation pair and must agree
within `1e-4` relative error. Quadrupling the pressure difference must
approximately double the flow; quadrupling friction must halve it, within
`1e-3` relative error. These scaling tolerances allow for pressure-dependent
density and acceleration. Phase fractions must remain in the intended
liquid, mixture or vapor range. These are steady discrete-equation and
limiting-case checks, not a choking or critical-flow model.

When no flow is prescribed, a plain HEM pipe joining two static-pressure
endpoints starts Newton iteration with a Darcy estimate based on the pressure
difference and summed resistance at the guessed states. Element orientations
set the seed signs. This avoids starting the quadratic momentum balance at
zero flow; gravity, heating and acceleration are still handled by the full
nonlinear residual, not the initial estimate. Existing stagnation-boundary
seeding and default single-phase behavior are unchanged.

### First transient HEM increment: sealed inventories

The sealed-inventory checks use nonbranching HEM pipes without
stream-state or pressure boundaries. Endpoint `mdot=0` or `v=0` conditions
are allowed; absent endpoint flow conditions also imply no external flow.
The existing prescribed-friction and heat-source restrictions still apply.
Configured components remain explicitly unsupported; ideal transient tees
are covered separately below.

Specify `p_0(x,y,z)` in Pa and either `h_0(x,y,z)` in J/kg or a subcooled
`T_0(x,y,z)` in K. The function argument count follows the problem's embedding
dimension. `h_0` requires HEM and cannot be combined with `T_0`; it uses the
checked pressure-enthalpy evaluator and supports all three phase regimes.
`T_0` is converted to enthalpy at the initial pressure. Initial `v_0` uses
the pressure-enthalpy density with HEM rather than interpreting enthalpy as
temperature. The existing `mdot_0`/`v_0` mutual exclusion remains.

Initial fields skip the steady solve and initialize each control volume with
`M=V*rho` and physical `U=V*(rho*h-p)`. Before time integration, HEM stores
`E=U-h_origin*M`, with each node's `h_origin` fixed to its initial enthalpy.
The existing implicit PETSc time integration and mass/internal-energy balances
are reused, including invalid-trial-state
domain reporting. For a rigid sealed volume, phase evolution is isochoric,
not isobaric: cooling can cause liquid to enter the dome or vapor to condense,
while heating can take a mixture into either pure-phase region.

[`thermal-hydraulics-hem-inventory.fee`](../tests/thermal-hydraulics-hem-inventory.fee)
checks uniform heating/cooling and zero power, temperature-based subcooled
initialization, and crossings from liquid/vapor into the dome and from the
dome into liquid/vapor. At every time step it verifies total mass, spatial
uniformity and `U(t)-U(0)=q*A*L*t`, using the nodal half-element inventory
weights. Initial pressure and the supplied thermal state are checked too.
The combined normalized error must remain below `2e-6`, and crossing tests
require a genuine change of phase fraction, not just clipped endpoint output.

These tests use `snes_atol=snes_rtol=1e-10` and `snes_stol=1e-12`.

[`thermal-hydraulics-hem-time.fee`](../tests/thermal-hydraulics-hem-time.fee)
adds fixed-step backward-Euler verification with a heat ramp
`q(t)=q_0*(1+t/t_end)`, for positive and negative `q_0`. Unlike constant
heating, this introduces a measurable time-integration error. Five steps
(`0.02`, `0.01`, `0.005`, `0.0025`, `0.00125` s) share `t_end=0.2` s and
explicitly disable adaptive stepping.

The independent continuum heat input is
`q_0*A*L*(t+t^2/(2*t_end))`. Backward Euler's right-endpoint quadrature adds
`q_0*A*L*t*dt/(2*t_end)`. At every step, normalized mass and discrete-energy
errors must remain below `2e-6`; the final continuum-energy error normalized
by `abs(q_0)*A*L*t_end` must agree with `dt/(2*t_end)` within `2e-6`.
Mixture final pressure, temperature, enthalpy and quality must show signed
successive-difference ratios between `0.35` and `0.7`. Finest-grid changes
must be below 100 Pa, 0.01 K, 100 J/kg and `5e-5` respectively. Density
remains constant rather than being assigned a spurious convergence order.

Ten corresponding subcooled heating/cooling cases initialize both the
default and HEM formulations at 1 MPa and 400 K. They check the same mass
and heat-quadrature contracts, and compare final pressure within
`1e-7*(1+abs(reference))`, and temperature, enthalpy and density within
`1e-8*(1+abs(reference))`.

Stable-branch p-h inversion now resolves temperature to floating-point
precision while retaining the checked enthalpy residual contract. Stopping
at a fixed `1e-7` J/kg inversion error had introduced noise into transient
finite-difference Jacobians, causing inaccurate or rejected fine-step
subcooled runs. Steady equivalence tests also set explicit nonlinear
tolerances so their comparisons measure the formulations rather than early
solver termination.

### Flowing-pipe HEM transients

Nonbranching HEM pipes also support flowing transients with the existing
endpoint `p`, `h`, subcooled `T`/`rho`, and `mdot`/`v` boundaries, prescribed
friction and heat sources. With no initial fields, the existing PETSc
startup solves the steady state at `t=0` before integrating. Explicit
`p_0`, `h_0`/`T_0` and `mdot_0`/`v_0` fields instead initialize consistent
inventories, with unspecified fields retaining the boundary-based guess.
Sealed pipes still need initial fields to avoid requesting an unconstrained
steady solution. Ideal shared-node branching also supports transient storage
as described below; components, stagnation and wall temperature models remain
explicitly unsupported.

[`thermal-hydraulics-hem-flowing.fee`](../tests/thermal-hydraulics-hem-flowing.fee)
checks twelve fixed-step backward-Euler cases: positive/negative
inlet-enthalpy and volumetric-heating steps in both flow directions,
explicit enthalpy initialization, and subcooled inlet steps. The mixture
cases require an outlet-quality response greater than 0.05 in the intended
direction; subcooled cases retain zero phase fractions. Startup state,
mass conservation and integrated energy conservation are each checked
within `1e-7` normalized error.

Inventories are summed explicitly from the nodal half-element volumes:
quadrature of interpolated `rho*h` between nodes is not the solver's
stored internal energy when both fields vary spatially. The prescribed
pressure endpoint can accumulate mass in its half-cell, so its external
outflow is the adjacent signed pipe flow minus the backward-Euler change
of that half-cell's mass. The boundary-flux integrals include this term:
`M-M_0 = integral(m_in-m_out) dt` and
`U-U_0 = integral(m_in*h_in-m_out*h_out+Q) dt`.
Time-dependent boundary/source functions are evaluated at the integration
time. These tests verify transient storage and transport, not transient
tees or critical flow.

[`thermal-hydraulics-hem-transport.fee`](../tests/thermal-hydraulics-hem-transport.fee)
reuses the flowing-pipe conservation checks for small positive/negative
inlet-enthalpy steps (2000 J/kg) about a 1.5 MJ/kg mixture in both directions.
The small signal isolates transport from large phase/density changes. All
32 runs keep startup, mass and energy errors below `1e-7`. The inlet step is
aligned with the fixed grids: the 0.2 s sample is pre-step and the next
sample is post-step. A midpoint threshold prevents roundoff from shifting
this convention by one time step.

Time refinement holds 20 elements fixed and halves the backward-Euler step
from 0.02 to 0.0025 s. Mesh refinement holds 0.0025 s fixed and doubles the
element count from 5 to 40. Outlet 10%, 50% and 90% arrival times are
interpolated between time samples, and the 10--90% width measures front
spreading. All crossings must occur before 0.8 s; final normalized response
must lie in `[0.97,1.002]`, with backward response excursions below `1e-4`.

Signed successive time-grid differences must shrink by factors in
`[0.35,0.7]` for all arrival times and width. The last 50% arrival change is
limited to 0.002 s; the other changes to 0.015 s. For mesh refinement the
50% arrival uses the same ratio bounds; the outer arrivals and width use
`[0.6,0.9]`, reflecting diffusive upwind spreading rather than claiming
first-order width convergence. Width must decrease on every mesh and
remain below 0.15 s on the finest mesh; its last 50% arrival change must
be below 0.003 s.

An independent 1 MPa homogeneous density from the saturation pair gives
the small-signal plug-flow estimate `0.2+rho*A*L/mdot`. Finest-mesh 50%
arrival must agree within 0.005 s. These are independent-axis self-convergence
and limiting-case checks, not an exact nonlinear-front solution or proof
that spatial diffusion has vanished. Generated meshes are temporary and
cleaned up by the runner.

[`thermal-hydraulics-hem-phase-front.fee`](../tests/thermal-hydraulics-hem-phase-front.fee)
extends this coverage to large steps across both saturation boundaries:
0.75 <-> 0.95 MJ/kg and 2.6 <-> 2.9 MJ/kg, in both flow directions.
The 64 runs independently halve the fixed backward-Euler timestep from
0.01 to 0.00125 s at 20 elements, and double the mesh from 5 to 40 elements
at 0.0025 s. Vapor/mixture cases use the existing 2 m pipe; liquid/mixture
cases use a 0.02 m pipe at the same area and mass flow to bound the much
longer liquid transit time without increasing velocity. These short-pipe
cases exercise transport and phase changes, not a developed-flow benchmark.

The prescribed 1 MPa outlet fixes its saturation enthalpy, allowing an
interpolated phase-crossing arrival independent of the 10/50/90% response
levels. Initial/final qualities must occupy the intended different phase
regimes, and every response and phase crossing must occur between 0.2 and
0.8 s. Startup and nodal mass/energy errors remain below `1e-7`; final
response remains in `[0.97,1.002]`. Large-signal backward excursions are
bounded by `2e-4`, separately from the stricter small-signal check.

HEM transients default to PETSc's norm-minimizing `l2` line search, including
their steady startup solve. Condensation can temporarily reverse a pipe
flow during Newton iteration: the upwind flux then changes branch, and
backtracking can stall near zero flow. The `l2` search resolves the tested
startup failures without changing the residual equations, thermodynamics,
or conservation tolerances. Explicit line-search settings still override
this default; steady-only HEM and the default liquid model are unchanged.

These tests disable timestep rejection with `--ts_max_step_rejections=0` and require
every measured step to agree with the prescribed step within `1e-8`
relative error. Thus no hidden cutbacks enter the time-refinement results.
Successive absolute arrival/width changes may initially grow by at most
a factor of two, but the final change must be below 0.95 times the preceding
change, allowing 0.0001 s for interpolation effects near small differences.
Time refinement additionally requires the signed ratio of the last two
changes to lie in `[0.35,0.75]` for all arrivals and width, without that
interpolation allowance.
Final saturation-arrival changes are limited to 0.004 s; 50% arrival changes
to 0.004 s in time and 0.01 s in mesh refinement. Other changes are limited
to 0.01 s in time and 0.015 s in mesh refinement. Width must
decrease at every level and remain below 0.1 s on the finest level.
No constant-density residence-time limit or asymptotic first-order rate is
claimed for these nonlinear fronts. Parallel-network phase-front refinement
and the verified subset of phase-crossing tee refinement are covered below;
the remaining tee cases and experimental two-phase benchmark validation
remain open.

### Transient ideal HEM tees

Ideal shared-node mixing and splitting use the same transient balances as
plain pipes. The nonbranching restriction is removed; no additional junction
component, pressure loss, or instantaneous algebraic mixing rule is introduced.
The connection owns half the volume of each incident element, with
`M_j=V_j*rho_j` and `U_j=V_j*(rho_j*h_j-p_j)`. Its mass and energy can
accumulate while all outgoing streams carry its evolving equilibrium enthalpy.
Configured junction models and boundary conditions on the connection itself
remain rejected.

[`thermal-hydraulics-hem-tee-transient.fee`](../tests/thermal-hydraulics-hem-tee-transient.fee)
checks 30 fixed-step backward-Euler runs, starting from solved steady states.
Cases cover mixing and splitting, positive/negative inlet-enthalpy and
volumetric-power steps, unequal mixture streams, liquid and vapor regimes,
and transitions across both saturation boundaries. Every case is repeated
with reversed branch/main element orientation. The timestep is 0.01 s over
2 s; the 0.2 s sample is pre-step, using the same midpoint convention as the
flowing-pipe tests.

Whole-network inventories sum the nodal half-element volumes along each of
the three legs. Boundary fluxes include storage at the prescribed-pressure
endpoint. If that boundary temporarily supplies fluid during a mixing run
without a prescribed entering enthalpy, the flux carries its local nodal
enthalpy, matching the existing pressure-boundary semantics; splitting runs
prescribe the entering main-stream enthalpy explicitly.

The fixture independently checks the connection's integrated mass and energy
balances, reconstructing adjacent segment flows from nodal `mdot` averages
starting at the three endpoints. Its energy flux includes upwind enthalpy,
local heating and the existing small flow regularization. Junction errors
are normalized by the initial junction mass and by that mass times 3 MJ/kg;
network errors use the corresponding whole-network references.
The same reconstructed segment flows independently check Darcy friction,
acceleration and backward-Euler inertia on every segment. The maximum over
accepted steps of the summed absolute momentum residuals, normalized by
1000 Pa, must also remain below `1e-7`.
All startup and conservation errors must remain below `1e-7`. Every run
requires a junction-enthalpy change greater than 1000 J/kg in the intended
direction, relative junction-mass change above `1e-4`, and the intended
initial/final junction phase. Timestep rejection is disabled and actual
steps must match 0.01 s within `1e-8` relative error.

This fixture verifies transient junction storage and ideal mixing/splitting.
Parallel-branch flow distribution is checked separately below. Phase
separation, junction-loss closures and experimental two-phase validation
are not covered.

### Transient tee time and mesh refinement

The tee fixture also accepts the number of cells per branch, timestep, end
time and optional history-sampling interval as arguments 12 through 15.
Defaults remain four cells per branch, 0.01 s, 2 s and no history output.
The mesh generator's optional `N` sets each branch to `N` elements and the
main pipe to `2*N`. Inventories, connection half-volumes, adjacent-node
enthalpies and endpoint-to-junction flow reconstruction follow that grid.
The inlet/source jump uses `0.2+dt/2`, retaining the pre-step sample at 0.2 s.

Sixty-four additional runs independently refine mixing and splitting
responses starting at 1.5 MJ/kg. Each applies either a positive/negative
0.2 MJ/kg entering-enthalpy step or uniform heating/cooling of
`+/-1e7` W/m3. Mixing uses normal elements; splitting reverses the
first branch and main-pipe elements. The original 30 cases cover both
element orientations for each mode.

Time refinement fixes `N=16` and halves backward-Euler timesteps through
0.02, 0.01, 0.005 and 0.0025 s. Mesh refinement fixes 0.0025 s and doubles
`N` through 4, 8, 16 and 32. Each run samples enthalpy and quality at the
connection and all endpoints every 0.02 s from 0 to 0.8 s, giving
41 common samples.
The convergence checks compare connection enthalpy and the physical
outgoing enthalpies: the main endpoint for mixing, both branch endpoints
for splitting.

Passing step fronts can produce misleading or cancelling corrections
at a single observation time. Instead, the tests compare successive-grid
enthalpy histories using the trapezoidally time-averaged absolute difference
on the common samples. Both successive ratios of those differences must
lie in `[0.35,0.8]`; zero coarse differences are not accepted as convergence.
The last correction must be below 1500 J/kg on the time axis and 2500 J/kg
on the mesh axis. Final-time enthalpy corrections are independently bounded
by 100 and 1500 J/kg, respectively. Every compared history must end with
an enthalpy change exceeding 1000 J/kg in the intended direction.

Every grid retains the startup, whole-network and local junction mass/energy
checks at `1e-7`, actual-step checks at `1e-8`, and a junction-mass excursion
above `1e-4`. Timestep rejection is disabled. Initial and final connection
and endpoint states remain mixtures. This verifies sampled-history
self-convergence on independent axes, not a universal pointwise order
for discontinuous fronts or convergence to an experimental solution.
Phase-crossing tee checks and their remaining blockers follow below;
phase-crossing parallel-network refinement is covered separately.

#### Phase-crossing tee refinement and remaining blockers

Twenty-four additional runs retain a verified liquid-to-mixture subset in
both element orientations. Heated mixing starts at 750 kJ/kg with uniform
power `1e7` W/m3; splitting starts at 760 kJ/kg with a `+200` kJ/kg
entering-enthalpy step. The prescribed branch rates remain 0.1 and 0.2 kg/s.
The longer 24 s window covers liquid transport to both splitting outlets.
Every history contains enthalpy and quality at the connection and all
endpoints on common 0.2 s samples.

Both cases independently refine time at `N=16`, with dt=0.2/0.1/0.05/0.025 s.
Heated mixing additionally refines mesh through `N=8,16,32,64` at dt=0.025 s.
The same `[0.35,0.8]` mean-correction ratios and mean/final enthalpy limits
as the mixture tests apply. Measured ratios are 0.514--0.622. Every compared
connection/outgoing history must start as liquid and end as mixture.
The first sampled arrival in the final phase must occur after 0.2 s and
before the final time; the finest-pair arrival change must not exceed two
sampling intervals, or 0.4 s here. This is a sampled phase-arrival bound,
not an interpolated crossing-time order claim. Heated arrivals are 1.4 s
at both observation points on the finest pair. The splitting time pair
gives connection arrivals 5.0/5.2 s and branch-outlet arrivals 13.0/13.0 s
and 9.2/9.4 s.

Eight additional mesh runs verify liquid-to-mixture splitting with the
same 760 kJ/kg initial state and `+200` kJ/kg entering step, using
`N=32,64,128,256` at dt=0.025 s in both orientations. Correction ratios
are 0.575012--0.788046; the largest finest-pair mean correction is
883.093 J/kg, and final corrections are zero at the printed precision.
Finest-pair mixture arrivals are 5.6/5.8 s at the connection,
14.8/15.2 s at the upper outlet and 10.4/10.4 s at the lower outlet.
The largest arrival shift meets the unchanged 0.4 s bound. Together
with the retained time sequence, this resolves the splitting case's
independent time/mesh refinement gap without solver or tolerance changes.

Eight further runs verify mixture-to-liquid condensation splitting in
both orientations. They start at 764 kJ/kg with a `-200` kJ/kg
entering-enthalpy step, retaining the same flows, 24 s window and 0.2 s
samples. Time refinement uses `N=16` and dt=0.1/0.05/0.025/0.0125 s.
The coarser dt=0.2/0.1/0.05/0.025 s sequence misses the 100 J/kg
final-time limit at the upper outlet (102.619 J/kg); no limit is relaxed.
The retained sequence gives correction ratios 0.509657--0.536665,
a largest finest-pair mean correction of 296.292 J/kg and largest final
correction of 46.4995 J/kg. Connection and both outlet histories start
as mixture and end as liquid. Finest-pair liquid arrivals are
3.2/3.4 s at the connection, 8.6/8.8 s at the upper outlet and
6.4/6.4 s at the lower outlet.

Eight mesh runs additionally verify this condensation case through
`N=32,64,128,256` at fixed dt=0.025 s, in both orientations.
Mean-correction ratios are 0.591243--0.665946; the largest finest-pair
mean correction is 1463.60 J/kg and the largest final correction is
0.000848 J/kg. Finest-pair liquid arrivals are 4.4/4.4 s at the
connection, 11.8/12.2 s at the upper outlet and 8.2/8.4 s at the lower
outlet. The upper-outlet shift reaches, but does not exceed, the
unchanged 0.4 s bound. This verifies independent sampled-history time
and mesh refinement of the retained condensation case, not a universal
pointwise order or validation against an independent physical benchmark.
The finer meshes are substantially more expensive than the time sequence.

Thirty-two further splitting runs verify both crossings of the vapor
saturation endpoint, in both element orientations. Mixture-to-vapor
starts at 2.6 MJ/kg with a `+300` kJ/kg entering step; vapor-to-mixture
starts at 2.9 MJ/kg with a `-300` kJ/kg step. The same 0.1/0.2 kg/s
branch rates apply. Histories run through 2 s on common 0.02 s samples.
Time refinement uses `N=16`, dt=0.02/0.01/0.005/0.0025 s; mesh
refinement uses `N=8,16,32,64` at dt=0.0025 s.
Time correction ratios are 0.621775--0.756984 and mesh ratios
0.512423--0.620025. The largest finest mean corrections are
626.840 J/kg in time and 211.967 J/kg in mesh; final corrections
are zero at printed precision. Finest-pair phase arrivals coincide:
mixture-to-vapor at 0.26/0.32/0.28 s and vapor-to-mixture at
0.24/0.28/0.26 s for the connection/upper/lower outlets.
All initial/final phase, balance, momentum, timestep and Newton checks
retain their existing limits. This verifies these entering-step cases,
not all heated/cooled vapor mixing configurations or an independent benchmark.

All startup, network/junction mass and energy, segment momentum and
timestep limits remain unchanged. The original 30 tee trajectories and
64 mixture-refinement runs also pass with the added momentum check.
Refinement permits up to 200 Newton iterations and ten line-search
iterations, without changing convergence tolerances or enabling timestep
rejection. The condensation sequence uses the cold-inflow safeguard below;
every accepted Newton solve also has a monitored residual norm below `1e-7`.

The larger tee matrix is **not** accepted:

- Liquid-to-mixture splitting mesh refinement at
  `N=8,16,32,64` still gives a 2576 J/kg finest junction mean correction,
  above 2500 J/kg. The upper-outlet phase arrival shifts from 13.8 to
  14.4 s, above the 0.4 s bound. The finer accepted sequence above
  replaces this failing coarse check.
- Condensation splitting mesh refinement at `N=8,16,32,64`, dt=0.025 s,
  fails in both orientations despite passing all physical and Newton checks.
  The upper-outlet finest mean correction is 3459.65 J/kg, above 2500 J/kg;
  its liquid arrival shifts from 10.0 to 11.0 s, and the lower-outlet
  arrival shifts from 7.2 to 7.8 s, both above the 0.4 s bound.
  Enthalpy correction ratios shrink (0.572413--0.756304), but these
  resolution/arrival failures require the finer accepted sequence above;
  the coarse sequence is not enabled.
- Other condensation and vapor phase-crossing tee configurations are not verified.
  Exploratory liquid cases with tenfold prescribed flows
  also exposed Newton failures; they are not part of the accepted subset.

The former condensation failure is now a solver-completion check:

```sh
mesh=$(mktemp /tmp/hem-tee-condensation-XXXXXX.msh)
gmsh -v 0 -1 -setnumber N 16 -setnumber Orientation 1 \
  tests/thermal-hydraulics-hem-branching.geo -o "$mesh"
./src/feenox tests/thermal-hydraulics-hem-tee-transient.fee \
  1 7.64e5 7.64e5 '(0-2e5)' 0 "$mesh" '(0-1)' unused=0 \
  'mdot=(0-flow1)' 'mdot=(0-flow2)' 'p=1e6 h=stream(t)' \
  16 0.2 24 0.2 --ts_type=beuler --ts_adapt_type=none \
  --ts_max_step_rejections=0 --snes_linesearch_max_it=10 --snes_max_it=200 \
  --thermal_hydraulics_snapshot=hem-tee-condensation.petsc
```

The run now completes. Replace the snapshot option with
`--thermal_hydraulics_replay=hem-tee-condensation.petsc` to replay it using
the same input and mesh; remove the temporary mesh afterward. Both
orientations retain all startup, network/junction mass and energy, segment
momentum and timestep limits. Final residual norms are below `2e-12`,
with zero replay mismatch, and the junction and both outlets become liquid.
Condensation and liquid-to-mixture splitting time and mesh refinement now
pass for the retained cases. Remaining phase-crossing cases remain open
before claiming the full tee phase-crossing matrix.

The original frozen condensation trajectory identified a nonlinear globalization
problem rather than a residual roundoff floor: its residual norm was
75.3667, with zero replay mismatch. After the entering stream
drops from 764 to 564 kJ/kg, the first accepted Newton iterate instead
heats the pressure-boundary node to about 774.3 kJ/kg. Subsequent iterates
cycle near 774.7 and 789.4 kJ/kg, with residual norms near 75.4 and 19.8.
The saturation-crossing safeguard alone did not provide an alternative
cold-side direction when Newton points away from the liquid branch.
PETSc's Jacobian comparison reports zero difference at the first two
forced iterates. Monotone backtracking also stalls, near residual norm
13.85, so replacing the line-search type alone is not a verified fix.

At a prescribed-pressure boundary the entering flow is
`dM/dt-net_in`, including endpoint storage. Its energy flux therefore
depends strongly on density as well as enthalpy. A separate local-balance
probe using production IF97, fixing the adjacent outgoing flow at its
initial 0.3 kg/s, illustrates the mechanism: for the endpoint volume
`3.125e-5` m3 and dt=0.2 s, the initial energy residual is -60000 W but
its enthalpy derivative is **positive**, about 1.483 W/(J/kg).
Local Newton consequently heats the node rather than cooling it.
The local cold root is about 620.18 kJ/kg, below the 762.68 kJ/kg liquid
saturation endpoint. This reduced calculation is not a coupled-network
solution; it demonstrates why the initial derivative can select the wrong
branch.

A guarded cold-inflow trial now supplements the default line search on
the first backward-Euler Newton iteration. It applies at a single-pipe
static-pressure/entering-enthalpy boundary when the state is mixture,
the entering stream is liquid, the residual calls for cooling but Newton
points toward heating, and frozen-mass mixing predicts a liquid state.
A bounded sequence of frozen-previous-mass/current-flow transport sweeps
propagates the cold inflow through the coupled cells, including nodal heat.
Only the separate trial vector receives consistent inventory definitions.
The trial replaces the direction only when it is in the EOS domain and
strictly reduces the full original residual norm. Accepted inventories,
residual equations, convergence tolerances and physical acceptance limits
are unchanged. Both orientations of the former first-step failure now
converge in 62 Newton iterations, below `1e-11`.
The module-local snapshot regression retains this forcing step in both
orientations, checking phase change, balances, momentum and exact replay.

### Transient HEM parallel split/rejoin

[`thermal-hydraulics-hem-parallel-transient.fee`](../tests/thermal-hydraulics-hem-parallel-transient.fee)
extends the existing two-pressure split/rejoin network to time-dependent
flow distribution. No new residual equations or correlations are needed:
nodal storage, segment inertia and shared-node mixing already apply to
this topology. Both boundary pressures are prescribed; no stream mass flow
or branch fraction is imposed.

Forty backward-Euler runs start from solved steady states with 1 MPa outlet
pressure and 2000 Pa driving pressure. Cases include a pressure increase to
4000 Pa, positive/negative inlet-enthalpy steps, one-sided heating/cooling,
unequal branch heating and resistance, and changes of the lower branch's
prescribed Darcy factor between one and four times the upper branch factor.
Pressure-step cases also cover liquid and vapor. Each case runs in both
physical flow directions and with reversed lead/upper-branch elements.
The step at 0.2 s uses a midpoint threshold; the timestep is 0.02 s, with
rejection disabled and actual-step relative error limited to `1e-8`.
Mixture/vapor runs continue to 5 s; liquid pressure-step runs use 20 s to
allow their slower inertial relaxation.

The fixture explicitly sums half-cell inventories over all four legs.
Both pressure boundaries include endpoint mass storage in their external
fluxes, with entering enthalpy prescribed only at the upstream boundary.
Integrated whole-network and both junction mass/energy balances are checked,
including local heating and the small upwind-flow regularization.
Junction errors use each junction's initial inventory references, as in
the tee checks.

Interior nodal `mdot` is an average, not a segment flow. Following the existing
network-verification approach, an interior mean and that node's mass
accumulation recover the first segment flow in each leg. Subsequent segment
flows are recovered from adjacent nodal means, not by imposing uniform flow
or a prescribed split. These reconstructed flows check every segment's
momentum balance, including `L/A*d(mdot)/dt`, Darcy friction and
density-change acceleration. Summed upper/lower path drops, including
inertia, must agree between the shared split/rejoin pressures. Because one
interior mass balance per leg is used for reconstruction, this is not an
independent residual check of those four mass equations.
The transient branch-fraction diagnostic uses the two interior midpoint
means; instantaneous branch port flows need not equal these means while
the branch inventories change.

Startup, integrated mass/energy errors, summed normalized segment momentum
errors and path-drop mismatch must each remain below `1e-7`. Momentum and
path errors are normalized by the initial 2000 Pa driving pressure.
Tests require a total-flow excursion above 1%, nonzero junction storage,
and summed absolute inertia above `1e-3` of the pressure scale. Symmetric
cases retain equal branch flows within `1e-7` throughout; asymmetric cases
require a branch-fraction excursion above 0.001, with the intended final
redistribution for heating/cooling and resistance changes.

The initial split agrees with the constant-density Darcy resistance ratio
within 0.001 absolute fraction. An independent 1 MPa saturation-pair density
also checks the initial mixture total flow against a resistive-network
estimate within 0.5%, allowing pressure/density and acceleration corrections.
Every transient's final total/branch flows and three stream enthalpies
must agree within `2e-5*(1+abs(reference))` with a separately solved steady
network using the final boundary, heat-source and resistance values.
These baseline cases check transient discrete balances, redistribution and
steady limits. The following cases add time/mesh self-convergence; neither
establishes stability/uniqueness for arbitrary boiling networks or
experimental two-phase validation.

### Transient parallel-network time and mesh refinement

The same fixture accepts the number of cells per geometric curve and the
timestep as arguments 14 and 15, retaining defaults of four and 0.02 s.
The mesh generator's optional `N` sets that cell count on all six curves.
Each lead has `N` elements and each complete parallel path has `2*N`.
Inventories, junction half-volumes, segment-flow reconstruction and inertia
checks use the actual cell count; no fixed eight-element path sum remains.
The inlet/source jump uses `0.2+dt/2`, retaining the pre-step sample at 0.2 s
on all aligned time grids.

Thirty-two additional runs refine heated and cooled upper-branch mixture
transients. They start at 1.5 MJ/kg with equal prescribed branch friction
and apply `q_upper=+/-1e7` W/m3 after 0.2 s, keeping the other branch
adiabatic. The normal-element/forward-flow configuration and the
reversed-element/reverse-flow configuration each cover both heat signs.
The original 40 cases independently cover the full direction/orientation
matrix.

Time refinement holds `N=8` fixed and halves the backward-Euler timestep
through 0.04, 0.02, 0.01 and 0.005 s. Mesh refinement holds 0.005 s fixed
and doubles `N` through 2, 4, 8 and 16. At the common transient time of 1 s,
the tests compare total entering pipe flow, the two branch midpoint flow
means, the rejoin mixed enthalpy, and the upper-branch fraction of the
sum of the two midpoint means. These are transient values, not the
settled-state observables of the preceding tests.

For each of those five observables, both signed successive-difference
ratios must lie in `[0.35,0.7]` on each independent refinement axis.
This rejects reversals or nonshrinking corrections without treating an
exactly zero coarse difference as convergence. The last timestep-halving
changes must remain below 0.002 kg/s for each flow, 100 J/kg for mixed
enthalpy and `5e-5` absolute branch fraction. The last mesh-doubling changes
are bounded by 0.01 kg/s, 250 J/kg and `7e-4`, respectively.

All startup, network/junction mass and energy, segment momentum and path
checks retain the `1e-7` normalized tolerance on every grid; actual steps
must agree with the prescribed timestep within `1e-8` relative error.
Rejection remains disabled. Each case must show the expected redistribution,
mixed-enthalpy response, nonzero junction storage and segment inertia.
The observed ratios are consistent with first-order convergence for these
smooth-in-phase mixture responses. They do not prove an asymptotic rate
for arbitrary two-phase networks or remove the finite error on the other,
fixed axis. Phase-crossing network enthalpy/phase-arrival refinement is
covered below; low-quality flow convergence and experimental benchmark
validation remain future increments.

### Phase-crossing split/rejoin diagnostics and startup consistency

The parallel transient fixture's optional argument 16 enables history output
at the requested sampling interval; its default of zero preserves the
original three-row summary. Samples contain enthalpy and quality at the fixed
upper-branch midpoint, physical rejoin and physical outlet, together with the
total entering and two branch-midpoint flow means. Each history row has ten
columns, beginning with time. No moving, mesh-dependent observation point is
used. The original final summaries are still emitted when sampling is enabled.

Initial phase-front probes did not establish a passing refinement matrix.
Runs configured for mixture-to-liquid condensation exhausted Newton
iterations near a residual floor of order `1e-11` to `1e-10`. Frozen-step
replay located one such failure before cooling began: saturation switching
was not its cause. Larger iteration budgets and trial tolerances did not
resolve the complete matrix while preserving the `1e-7` summed
segment-momentum limit; no tolerance workaround is enabled.

The steady solve leaves small algebraic errors in the redundant mass and
internal-energy unknowns. Carrying these errors into TS forces the first
Newton solve to adjust the conserved state even without external forcing,
introducing derivative/cancellation noise. HEM now reconstructs these
inventories exactly from the converged p-h state once, before TS starts:
`M=V*rho` and `E=V*(rho*(h-h_origin)-p)` for the supported ideal HEM nodes,
where `h_origin` is the initial enthalpy at each node. Pressure,
enthalpy and pipe flows are unchanged. This is initial-condition consistency,
not a per-step projection: subsequent stored inventories and time derivatives
remain solver unknowns. Single-phase initialization, solver tolerances,
time-derivative arithmetic and rejection settings are unchanged.

The energy coordinate addresses a separate multi-step precision issue.
In absolute-energy coordinates, tiny inventory changes leave `Udot` and
`h*Mdot` nearly equal, even though their difference sets the energy residual.
A fixed origin gives the equivalent expression
`Edot-(h-h_origin)*Mdot`. No derivative of the origin is present, and
neighbor-to-neighbor enthalpy differences and boundary streams still use
physical enthalpy. The origin may vary spatially but never changes during
the transient. Steady HEM and single-phase coordinates are unchanged.

Constitutive-definition errors must also be small compared with the
per-step fluxes: density-based postprocessing differences these inventories
and then differences reconstructed flows again for momentum. Transient
HEM therefore normalizes mass and reference-energy definition residuals
by `mdot_ref*dt` and `mdot_ref*h_ref*dt`, respectively, using the current
PETSc timestep. This intentionally tightens their rate consistency relative
to the previous fixed density scales. Balance residual scales, SNES/TS
tolerances and the `1e-7` physical conservation/momentum limits are unchanged.
There is no per-step projection, custom derivative formula or tolerance
relaxation; PETSc's colored finite-difference Jacobian sees the same
transformed residual as the nonlinear solve.

For example, the following case starts from 0.764 MJ/kg and cools only the
upper branch after 0.2 s. It previously failed at the unforced first step
with PETSc 3.22.5, but now completes through 1.2 s in both flow directions
and element orientations, with the original strict tolerances.
The command uses the current rejection-option spelling; older PETSc
releases also need their supported equivalent configured to zero.
Capture is opt-in and overwrites the binary snapshot at each monitored
Newton iterate, leaving the final iterate on success or the last monitored
iterate on failure:

```sh
mesh=hem-step.msh
snapshot=hem-step.petsc
gmsh -v 0 -1 -setnumber N 8 tests/thermal-hydraulics-hem-parallel.geo -o "$mesh"
./src/feenox tests/thermal-hydraulics-hem-parallel-transient.fee "$mesh" \
  1 1 7.64e5 1 '(0-4e6)' 0 0 0 0 inlet outlet 1.2 8 0.04 0.04 \
  --ts_type=beuler --ts_adapt_type=none --ts_max_step_rejections=0 \
  --snes_linesearch_max_it=10 --snes_max_it=200 \
  --thermal_hydraulics_snapshot="$snapshot"

./src/feenox tests/thermal-hydraulics-hem-parallel-transient.fee "$mesh" \
  1 1 7.64e5 1 '(0-4e6)' 0 0 0 0 inlet outlet 1.2 8 0.04 0.04 \
  --thermal_hydraulics_replay="$snapshot" --snes_max_it=0 > hem-step.txt
```

Replay is a residual diagnostic, not restart: it skips nonlinear iteration
and time integration, checks the captured geometry, coefficients and boundary
conditions against the supplied model at the saved time, and exits after
reporting. Keep the same input arguments, mesh numbering and PETSc build.
Changing solver tolerances does not affect replay. A nonzero difference
between saved and replayed residuals is an error, not a successful diagnostic.

Snapshots retain the previous and older accepted states, the initial Newton
state and its exact TS derivative, the current iterate and its exact TS
derivative, the saved residual, time information and reference scales.
Format 4 also retains each fixed enthalpy origin and identifies the
timestep-based definition normalization. Replay remains compatible with
format 2 (absolute energy) and format 3 (reference energy with the older
definition scales); it restores the corresponding residual coordinates.
Capture currently requires serial HEM, backward Euler and no heat structures
or merged nodes. Momentum reconstruction additionally requires open chains
between endpoints/junctions, at least two elements per chain and consistent
element orientation within each chain; replay explicitly rejects unsupported
single-element legs or closed degree-two loops.

The report contains:

 * `TH_REPLAY`: saved time, previous time, timestep, Newton iteration,
   residual L2 norm and exact replay mismatch.
 * `TH_BLOCK`: count, scaled L2/L-infinity norms, worst scaled row and
   physical L-infinity norm for mass, pressure boundary conditions, energy,
   momentum, mass definition and stored-energy definition. Physical units are
   kg/s, Pa, W, Pa, kg and J, respectively.
 * `TH_ROW`: signed scaled and physical residuals with zero-based row,
   node/pipe index and coordinates (the first endpoint for a pipe).
   `TH_STATE` and `TH_PIPE` identify local thermodynamic states and exact
   transient derivatives. `TH_STATE` reports physical `Udot`, stored `Edot`
   and `h_origin`; the energy-definition block is for `E`. Both initial and
   current Newton states are reported.
 * `TH_MOMENTUM_PIPE` and `TH_MOMENTUM`: direct momentum residuals versus
   those obtained by reconstructing pipe flows from nodal means and density
   accumulation, using the same production momentum residual.
 * `TH_DERIVATIVE`: difference between simple backward differences and
   the exact captured TS derivative. Floating-point operation ordering can
   make this nonzero even when residual replay is exact.

With PETSc 3.22.5, the pre-fix captured failure is at **0.04 s**, iteration 200,
before the source changes at 0.2 s. Replay mismatch is exactly zero and the
scaled residual L2 norm is `2.3054e-11`. The energy block dominates
(`2.2879e-11` L2, `8.5206e-9` W physical maximum at node 33).
The initial Newton state has zero mass and energy residuals, but tiny
nonzero momentum and conserved-definition residuals. After iteration,
small state changes introduce transient derivative/cancellation noise.
Initial mass/energy definition errors reach `2.2249e-13` kg and
`1.7008e-7` J. At node 33 of the failed iterate, `Udot=7.1153e-7` W and
`h*Mdot=7.0028e-7` W compete with only `2.7274e-9` W from advection/sources.
Exact startup inventory reconstruction removes this failure without a
Jacobian or integrator change. It does not remove all floating-point
derivative noise or establish convergence of every phase-crossing case.

The direct and reconstructed sums of absolute momentum residuals are
`1.2740e-8` Pa and `3.9348e-8` Pa. Both remain well below the fixture's
`1e-7` normalized limit after division by 2000 Pa. Thus this particular
failure is not explained by a discrepancy in the fixture's flow
reconstruction.

After the startup-only fix, the complete forward cooling run had maximum normalized
mass/energy and junction inventory errors below `5e-13`; its summed
segment-momentum error is `5.27e-11`, below the unchanged `1e-7` limit.
The upper-branch midpoint, rejoin and outlet all reach liquid by 1.2 s.

Focused capture/replay checks, including reversed flow, unchanged normal
output, model mismatch, unsupported integrator and a deliberately failed
Newton solve, can be run with the following command. The same script checks
spatially varying origins, a BDF smoke case, unforced startup, the six former
condensation failures and coarse-mesh boiling momentum consistency in both
flow directions/orientations:

```sh
sh src/pdes/thermal_hydraulics/tests/snapshot.sh
```

On older PETSc builds, configure their supported step-rejection equivalent
to zero when running these fixed-step tests.

#### Independent phase-crossing recheck

The reference-energy and rate-consistent-definition recheck passes all
64 fixed-step cases with PETSc 3.22.5. The complete matrix is enabled in
`tests/thermal_hydraulics.sh`. Each transition has 16 cases: both flow directions/element
orientations, four timesteps (0.04, 0.02, 0.01 and 0.005 s) at `N=8`,
and four meshes (`N=2,4,8,16`) at 0.005 s. Time and mesh refinement
are independent; the common `N=8`, 0.005 s case is run on both axes.
All runs retain the fixture's `snes_atol=snes_rtol=1e-12`,
`snes_stol=1e-14`, disabled step rejection, ten line-search iterations
and a 200-iteration Newton budget. No tolerance workaround is used.

| Transition | Initial h (MJ/kg) | Upper source (MW/m^3) | End time (s) | Completed / 16 |
|:-----------|-----------------:|---------------------:|-------------:|---------------:|
| Liquid to mixture | 0.760 | +10 | 1.0 | 16 |
| Mixture to liquid | 0.764 | -4 | 1.2 | 16 |
| Mixture to vapor | 2.76 | +10 | 1.0 | 16 |
| Vapor to mixture | 2.79 | -10 | 1.0 | 16 |

All 64 cases pass the unchanged `1e-7` startup, mass/energy,
junction inventory, segment momentum and path checks, the `1e-8` relative
timestep check, the phase endpoints and the flow/storage/inertia response
checks.

For all four transitions, enthalpy histories at the fixed
upper midpoint, physical rejoin and physical outlet also pass refinement
and phase-arrival checks in both directions. Histories are sampled every
0.04 s for the enthalpy checks; flow checks below use every accepted step.
Successive-grid corrections use the time-mean absolute difference
with trapezoidal endpoint weights, not a possibly cancelling final-time
difference. The two successive correction ratios for each signal lie in
`[0.35,0.85]`. Observed ranges over both directions and all three signals are:

| Transition | Time correction ratios | Mesh correction ratios |
|:-----------|:-----------------------|:-----------------------|
| Liquid to mixture | 0.455--0.552 | 0.453--0.742 |
| Mixture to liquid | 0.501--0.634 | 0.613--0.809 |
| Mixture to vapor | 0.517--0.547 | 0.492--0.525 |
| Vapor to mixture | 0.525--0.554 | 0.512--0.611 |

The last mean/final corrections stay below 1000/500 J/kg on the time axis
and 2500/4000 J/kg on the mesh axis. Each signal reaches its target phase
after forcing begins and before the end time, changes enthalpy in the
expected direction by more than 1000 J/kg, and has a finest-pair arrival-time
change no greater than 0.12 s. These enthalpy and phase-arrival results do
not by themselves establish convergence of oscillatory flow histories.

The startup-only formulation had completed 58 of these 64 cases.
Condensation still exhausted Newton iterations at `N=8`, dt=0.02 and
0.01 s, and at `N=16`, dt=0.005 s, in both directions. Startup consistency
alone was insufficient for subsequent unforced steps or finer grids.
Two historical frozen failures remain exactly replayable with their
originating property implementation:

| N | dt (s) | Failure time (s) | Scaled energy L2 | Maximum energy residual (W) |
|--:|-------:|-----------------:|-----------------:|----------------------------:|
| 8 | 0.02 | 0.06 | `3.5870e-11` | `1.0796e-8` |
| 16 | 0.005 | 0.375 | `1.3813e-10` | `3.0243e-8` |

The first occurs before cooling; the second occurs after cooling starts.
Both stop at iteration 200 with zero replay mismatch. Their direct and
reconstructed momentum sums, divided by the fixture's 2000 Pa reference,
remain below `1e-7`. The saved TS derivative differs from simple backward
differences by up to `1.21e-8` and `2.79e-8`, respectively; this diagnoses
precision sensitivity but is not by itself a complete cause. Reordering
the backward difference alone did not resolve convergence. Fixed
reference-energy coordinates removed those Newton stalls, but the
coarse-boiling momentum check then exposed definition errors amplified by
density/flow differencing. Timestep-based definition normalization resolves
that coupled error without changing the physical limit.

To capture the now-passing `N=8`, dt=0.02 s condensation trajectory, use
the mesh from the preceding example:

```sh
./src/feenox tests/thermal-hydraulics-hem-parallel-transient.fee "$mesh" \
  1 1 7.64e5 1 '(0-4e6)' 0 0 0 0 inlet outlet 1.2 8 0.02 0.04 \
  --ts_type=beuler --ts_adapt_type=none --ts_max_step_rejections=0 \
  --snes_linesearch_max_it=10 --snes_max_it=200 \
  --thermal_hydraulics_snapshot=hem-step-002.petsc
```

After completion, replay with the same input arguments and
`--thermal_hydraulics_replay=hem-step-002.petsc`. The final snapshot at 1.2 s
replays with exactly zero residual mismatch. Its maximum energy-definition
error is `1.16e-10` J and the physical energy residual maximum is
`3.34e-9` W. The direct and reconstructed momentum sums are
`9.89e-9` Pa and `3.02e-7` Pa, both below the unchanged normalized limit
after division by 2000 Pa. Existing properties, RELAP, transient tee and
smooth-mixture network refinement checks also pass. Fine-grid condensation
flow time convergence is verified below; phase-crossing tee refinement and
independent benchmark validation remain open.

#### Low-quality flow-history checks

The default [thermal-hydraulics runner](../tests/thermal_hydraulics.sh)
also checks total entering pipe flow, the two fixed branch-midpoint flow
means, and their fraction `upper/(upper+lower)`. The fraction is a midpoint
observable, not an instantaneous zero-storage junction partition.
Each run emits every accepted step. Adjacent-grid histories are compared
as piecewise-linear interpolants on their nested time grids: the checker
integrates their absolute difference, including interior zero crossings,
and finds its maximum. It does not filter, shift or time-average the flow
signals before comparison.

The three successive mean corrections must decrease; the final correction
ratio must not exceed 0.85. The finest-pair mean and maximum corrections
must be below 1% and 5% of each signal's initial value, respectively.
These are self-convergence and finite-correction checks, not bounds on the
error relative to an exact continuum solution. The original enthalpy,
phase-arrival, `1e-7` balance/momentum/path and `1e-8` timestep checks remain.

The passing subsets are liquid-to-mixture time refinement at `N=8` with
dt=0.04/0.02/0.01/0.005 s, and liquid-to-mixture and mixture-to-liquid
mesh refinement at `N=2,4,8,16` with dt=0.005 s. Both flow directions and
element orientations are checked. Mixture-to-liquid flow time refinement
uses a separate finer sequence at `N=8`, dt=0.005/0.0025/0.00125/0.000625 s
through 1.2 s, in both directions/orientations. Its original coarse-grid
lower-branch flow and fraction corrections still grow despite passing
enthalpy/phase-arrival checks; those coarse cases are retained unchanged,
not substituted by the fine sequence.

The fine condensation sequence passes the same physical and sampled
enthalpy/phase-arrival checks, together with the all-step flow-history
criteria. Both directions give the following results (rounded):

| Observable | Successive mean-correction ratios | Finest-pair relative mean | Finest-pair relative maximum |
|:--|:--|--:|--:|
| Total entering flow | 0.656, 0.677 | 0.199% | 1.34% |
| Upper midpoint flow | 0.653, 0.739 | 0.0681% | 3.39% |
| Lower midpoint flow | 0.763, 0.643 | 0.428% | 2.24% |
| Midpoint fraction | 0.765, 0.659 | 0.244% | 1.68% |

The fine enthalpy mean-correction ratios are 0.506--0.630. No solver or
acceptance tolerances are relaxed. The default runner enables this fine
sequence separately from the original 64-case phase-front matrix.

With PETSc 3.22.5, refining condensation to `N=8`, dt=0.00125 s originally
exposed a different Newton failure at 0.5375 s. Its frozen residual still
replays exactly with norm 553.46; mass/energy definitions dominate, rather
than a residual roundoff floor. A Newton step crosses a saturation boundary,
where the density derivatives change sharply.

The default transient HEM line search now safeguards saturation-crossing
Newton steps whose full-step residual does not decrease (or is outside
the property domain). A descending full Newton step is left unchanged.
Otherwise, the direction is limited to 10% beyond the first detected
liquid or vapor saturation crossing. The
crossing is bisected along the coupled pressure-enthalpy direction, and
the entire Newton direction is scaled together, including inventories and
flows. This permits entry into the new phase before rebuilding the Jacobian;
it does not clip quality or pin the state to saturation. Crossing fractions
no larger than the square root of machine epsilon are left to the line
search to avoid collapsing the direction at an already saturated iterate.
The safeguard is inactive during steady solves and when an explicit FeenoX
line-search type is selected. The existing line search still handles
out-of-domain trial rejection.

Both orientations of the former dt=0.00125 s failure now complete 1.2 s
without step rejection or changes to tolerances, residuals, inventory
coordinates or time-derivative arithmetic. The module
[`snapshot.sh`](../src/pdes/thermal_hydraulics/tests/snapshot.sh) regression
checks the trajectory through 0.56 s in both orientations: all 448 transient
solves and the steady startup must converge with scaled residual norm at
most `1e-7`, and the final frozen residual must replay exactly with direct
and reconstructed momentum sums below `2e-4` Pa. Coarse-boiling cases at
`N=2,4` retain the original full-trajectory balance and momentum checks;
unconditional crossing limiting regressed the reversed `N=4` momentum
check, which is why descending Newton steps must be preserved.
The complete 64-case phase-front matrix and its retained boiling time/mesh
and condensation mesh flow-history checks also pass with this safeguard.

This is a Newton-convergence regression, not acceptance of the fine-grid
flow-time matrix. Before the property-precision changes below, the forward
run's maximum normalized reconstructed momentum error was `1.05e-7`, just
above the unchanged `1e-7` limit; the reversed run reached `8.18e-8`.
The earlier dt=0.000625 s baseline completed with error `7.83e-7`.

Equivalent backward-Euler endpoint and subtract-before-scaling derivative
experiments reduced the fine-step momentum discrepancy but did not satisfy
all checks robustly; tighter step tolerances also failed during unforced
steps. None of those arithmetic or tolerance experiments is enabled.

#### Fine-step momentum precision

The first dt=0.00125 s momentum-limit violation occurred at 0.1775 s,
before cooling. Its direct summed segment residual was only `5.15e-8` Pa,
but reconstruction from nodal flow means and density-based accumulation
gave `2.10e-4` Pa, exceeding the `2e-4` Pa limit. The largest algebraic
mass-definition error was `2.98e-13` kg. Differencing that error to recover
flow, then differencing flow for inertia, amplifies it twice as the timestep
shrinks. At dt=0.000625 s the first violation occurred at 0.2025 s.

Small pressure perturbations at fixed low-quality enthalpy exposed noise
in the IF97 saturation-temperature inverse and liquid Gibbs derivatives.
These calculations now retain `long double` intermediate precision:
the region-4 inverse uses two square roots for the fourth root, and the
region-1 Gibbs polynomial uses integer powers and extended-precision sums.
Liquid density and enthalpy also cancel their pressure/temperature reference
factors algebraically before evaluation. The public state, solver vectors
and inventories remain double precision; no property coefficients, phase
boundaries, timestep arithmetic or solver tolerances are changed.

Improving the saturation inverse alone reduced the dt=0.00125 s forward
momentum maximum to `1.61e-8`, but the finest trajectory stalled near a
small residual at 0.61375 s. Retaining liquid Gibbs precision as well
allows the dt=0.000625 s forward trajectory to complete 1.2 s with maximum
normalized reconstructed momentum error `4.40e-8`, below the unchanged
`1e-7` limit. The reversed finest trajectory still stalled near a residual
floor at 0.93 s, so property precision alone was insufficient.

The default transient HEM Newton precheck now also accounts for rounding
of primary-state updates. For a Newton direction `Y` and state `X`, its
realizable p-h direction is `X-(X-Y)`. Let `dY` denote the difference
between that direction and `Y`, with zero entries outside p-h. The
precheck evaluates `J*dY` and compensates the mass/energy direction
entries by minus their respective definition scales times the
corresponding product rows. Thus the linearized constitutive equations
are unchanged by rounding of p-h, instead of asking the inventory
unknowns to follow an enthalpy change that rounds away. The residual,
Jacobian construction, convergence tests and tolerances are unchanged.
This is a correction to the Newton search direction, not a reconstruction
or projection of accepted inventories. The existing saturation-crossing
safeguard subsequently acts on the entire direction as before.

With both property precision and realizable-update compensation, the
dt=0.000625 s full trajectories complete with maximum normalized momentum
errors `3.55e-8` forward and `3.90e-8` reversed. No centered density or
pressure inventories, alternative energy definitions, changed timestep
arithmetic, or line-search-type changes are enabled.

The property unit test checks low-quality density increments under
`1e-8` Pa pressure changes against a larger-scale local derivative.
The module trajectory tests also cover dt=0.00125 and 0.000625 s through
1.2 s in both orientations, retaining all startup, network/junction
mass/energy, momentum, path and timestep limits. These physical checks
are prerequisites for the separate all-accepted-step condensation
flow-time refinement check above, not a substitute for history convergence.

Frozen captures remain exactly replayable with the property implementation
that produced them. Historical captures made before these precision changes
need that earlier executable for byte-identical residual replay; new captures
are checked for exact replay with the updated executable.

### Thermodynamic property verification

After bootstrapping/configuring, run:

```sh
make -C src check-thermal-hydraulics-properties
```

This C test is also run by `make check` and `make check-th`, independently of
Gmsh. It links the production property code and captures its error messages.
[`properties.c`](../src/pdes/thermal_hydraulics/tests/properties.c)
checks published values from
[IAPWS R7-97(2012)](https://iapws.org/public/documents/UWTF-/IF97-Rev.pdf),
tables 5, 15, 35 and 36, with relative tolerance `1e-8`. All three region-2
table-15 states are tested, including the 30 MPa forward state; this does not
extend the checked HEM pressure range above 16.5292 MPa.

Tests additionally cover pressure-enthalpy round trips on both stable branches
(temperature error at most `1e-9` K), zero/one-quality and near-endpoint limits,
mixture mass/volume/internal-energy identities, crossings of both saturation
enthalpies, domain endpoints and their adjacent representable pressures, and
diagnostic/non-success contracts for invalid or unsupported states.

Unit-test sources and build rules live under each PDE module's `tests/`
subdirectory. `autogen.sh` excludes these sources from the solver and appends
module-local `tests/Makefile.am` fragments only when present. Removing a PDE
module and rerunning `autogen.sh` and `configure` therefore removes its unit-test
targets as well; the shared build template contains no module-specific tests.

### Single-phase regression baseline

Run `make check-th` with a PETSc-enabled build and Gmsh available. Both
[`thermal_hydraulics.sh`](../tests/thermal_hydraulics.sh) and
[`relap7.sh`](../tests/relap7.sh) belong to this group.

The focused baseline checks are:

 * [`thermal-hydraulics-state.fee`](../tests/thermal-hydraulics-state.fee):
   density and enthalpy against IAPWS R7-97(2012), table 5, at (3 MPa, 300 K),
   (80 MPa, 300 K) and (3 MPa, 500 K). The sum of relative density, enthalpy
   and temperature errors must be below `1e-8`.
 * [`thermal-hydraulics-conservation.fee`](../tests/thermal-hydraulics-conservation.fee):
   steady mass, momentum and energy balances for forward/reverse flow with
   positive, negative and zero volumetric heating. Momentum includes
   Darcy friction and density-change acceleration. The energy check accounts
   for the heated inlet half-volume when comparing endpoint nodal enthalpies.
   The summed dimensionless error must be below `1e-7`; momentum is scaled
   by 1000 Pa.
 * [`thermal-hydraulics-inventory.fee`](../tests/thermal-hydraulics-inventory.fee):
   a sealed, initially stagnant pipe under uniform heating or cooling.
   Integrals use the same half-element volumes as the nodal inventories:
   `M = A integral(rho dx)` stays constant and
   `U = A integral((rho*h-p) dx)` changes by `q*A*L*t`.
   The sum of maximum relative mass drift and maximum energy error, normalized
   by the total imposed heat over the run, must be below `1e-7`. Tight nonlinear
   tolerances separate inventory conservation from algebraic-solve error.

Existing RELAP-7-related regressions additionally exercise startup transients,
junctions, pumps, closed-loop mass conservation with several time integrators,
heat structures, heat exchangers and stagnation boundary conditions. These are
regression and discrete-conservation checks, not a claim of completed
two-phase validation or mesh/time-step convergence studies.
