 * [`laplace`](https://github.com/seamplex/feenox/tree/main/src/pdes/laplace)
 * [`thermal`](https://github.com/seamplex/feenox/tree/main/src/pdes/thermal)
 * [`mechanical`](https://github.com/seamplex/feenox/tree/main/src/pdes/mechanical)
 * [`modal`](https://github.com/seamplex/feenox/tree/main/src/pdes/modal)
 * [`neutron_diffusion`](https://github.com/seamplex/feenox/tree/main/src/pdes/neutron_diffusion)
 * [`neutron_sn`](https://github.com/seamplex/feenox/tree/main/src/pdes/neutron_sn)
 * [`thermal_hydraulics`](https://github.com/seamplex/feenox/tree/main/src/pdes/thermal_hydraulics)

## Thermal-hydraulics: thermodynamic foundation for HEM

The current model remains single-phase IF97 region-1 liquid water. Pressure and
temperature are the nodal primary unknowns; pipe mass flows and nodal mass and
internal-energy inventories retain their existing equations. No fluid/model
selection keywords or two-phase network equations are enabled yet.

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
input keywords, and are not yet used by the network solver.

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

Model selection, pressure-enthalpy network unknowns, two-phase boundary
conditions, mixture transport/friction and boiling heat transfer remain
subsequent increments. No two-phase transport coefficients or mixture heat
capacity are inferred from the existing liquid correlations.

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
