 * [`laplace`](https://github.com/seamplex/feenox/tree/main/src/pdes/laplace)
 * [`thermal`](https://github.com/seamplex/feenox/tree/main/src/pdes/thermal)
 * [`mechanical`](https://github.com/seamplex/feenox/tree/main/src/pdes/mechanical)
 * [`modal`](https://github.com/seamplex/feenox/tree/main/src/pdes/modal)
 * [`neutron_diffusion`](https://github.com/seamplex/feenox/tree/main/src/pdes/neutron_diffusion)
 * [`neutron_sn`](https://github.com/seamplex/feenox/tree/main/src/pdes/neutron_sn)
 * [`thermal_hydraulics`](https://github.com/seamplex/feenox/tree/main/src/pdes/thermal_hydraulics)

## Thermal-hydraulics: single-phase foundation for HEM

The current model remains single-phase IF97 region-1 liquid water. Pressure and
temperature are the nodal primary unknowns; pipe mass flows and nodal mass and
internal-energy inventories retain their existing equations. No fluid/model
selection keywords or two-phase closures are enabled yet.

The internal fluid interface in
[`thermal_hydraulics.h`](../src/pdes/thermal_hydraulics/thermal_hydraulics.h)
evaluates a complete thermodynamic state through `state_pT(p,T)`, returning
pressure (Pa), temperature (K), density (kg/m^3) and specific enthalpy (J/kg).
Initialization, residuals, entering boundary streams and result fields use this
same interface. Transport properties and the density-to-temperature inverse
remain separate callbacks. The IF97 state evaluator uses the existing property
functions, without changing their formulas, validity warnings or error handling.

This is not yet a HEM state law: pressure and temperature cannot determine
quality in the saturation dome. A pressure-enthalpy evaluator, saturation
properties and formulation selection are subsequent increments.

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
