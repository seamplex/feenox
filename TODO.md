# Quick fixes

 * move `thermal_hydrualics.sh` to a subdir in `tests` like MMS
 * move explanation in `doc/pdes.md` to `doc/thermal_hydraulics.md` (and add others)

# Prioritized roadmap

## P1---known defects and regression coverage

 * triage the remaining open issues
   - close issue #6 after verifying the existing GSL CBLAS workaround on Fedora
   - add a `pkg-config` fallback for PETSc on Fedora and resolve issue #5
   - answer issue #23 with the current SunCAE/FreeCAD status and close or move it to Discussions
 * make the thread-policy test deterministic and enable it in CI
 * run the CalculiX integration test in at least one CI job

## P1---CI and release engineering

 * upgrade `actions/checkout` to a supported major version
 * add a build matrix
   - Ubuntu with GCC, all dependencies and the full test suite
   - Ubuntu with Clang
   - Fedora, including PETSc and GSL discovery
   - a minimal build without GSL, PETSc or SLEPc
 * add AddressSanitizer and UndefinedBehaviorSanitizer jobs for the dependency-light core
 * run `make distcheck` in release or scheduled CI
 * run the existing test groups as separate parallel CI jobs
 * require passing pull-request CI before merging into `main`

## P2---verification, maintainability and performance

 * develop thermal-hydraulics verification and validation alongside two-phase implementation
   - characterize the current single-phase behavior before changing shared equations
     - initial baseline covered: IF97 reference states, forward/reverse steady
       conservation with heating/cooling, and sealed-pipe transient inventories
       (see `doc/pdes.md`)
   - documented conservation tests
   - transient benchmark comparisons
   - pump, junction and heat-structure verification
   - tolerance and mesh-refinement studies
   - single-phase limits for every two-phase model
   - phase-appearance and phase-disappearance tests
 * classify every `XFAIL_TESTS` entry as either
   - an expected rejection contract that asserts its diagnostic and exit status, or
   - unresolved technical debt
 * convert this backlog into milestones grouped by correctness, V&V, interoperability,
   performance and future research
 * benchmark FEM optimizations before changing core data structures
   - reuse matrices when coefficients are constant
   - cache Jacobians for straight elements
   - separate bulk and boundary elements
   - reduce per-Gauss-point allocation
   - improve data locality
 * add contributor and security documentation
   - build and test instructions
   - patch-submission and numerical-test guidance
   - vulnerability-reporting policy

## Feature sequence

 * incremental two-phase thermal hydraulics
   - preserve the current single-phase model as the default
   - introduce fluid-property, equation-of-state and model interfaces without changing behavior
     - initial state interface in place: `state_pT` returns p, T, rho and h for
       the existing liquid-water model
     - property-level HEM in place: saturation and p-h states with IF97
       regions 1/2/4, quality, void fraction and internal energy; pressure is
       limited to p_sat(623.15 K), with explicit rejection outside the domain
     - opt-in `PROBLEM ... TWO_PHASE_MODEL HEM` uses p-h unknowns for steady,
       plain pipes with explicit positive f, subcooled T/rho or general h
       entering conditions, prescribed q and q_wall; forward/reverse
       subcooled equivalence and heated boiling/condensing conservation tests
       in place; ideal steady branching/mixing/splitting supported;
       sealed/flowing HEM transients with ideal shared-node mixing/splitting,
       steady startup or explicit initial fields supported; transient tees
       and pressure-driven parallel split/rejoin networks verified;
       mixture tee/parallel-network time/mesh refinement and parallel-network
       phase-front refinement in place; configured components and independent
       validation remain
   - `FLUID` to choose light or heavy water or another fluid
   - `TWO_PHASE_MODEL` to choose the formulation
   - implement a homogeneous-equilibrium or homogeneous-mixture model first
   - add steady-state cases before transient cases
   - test saturated-liquid, saturated-vapor and zero/one-quality limits
     - property tests cover both limits, mixture identities, stable-branch
       inversion and saturation crossings; heated-pipe integration tests
       cross both saturation boundaries in both flow directions
     - solver-level fixed-pressure inlet tests cover qualities 0/1,
       1e-8/1-1e-8, enthalpies on both sides of saturation, and heating/cooling
       from both endpoints in both flow directions
   - verify mass, momentum and energy conservation at each increment
     - heated/cooled HEM pipes verified on 20/40/80/160/320 elements in both
       directions: first-order pressure-drop and phase-location
       self-convergence, continuum enthalpy error and discrete conservation
     - upward/downward boiling/condensing and adiabatic liquid/vapor pipes
       verify each momentum segment and total pressure balance with gravity,
       friction and acceleration
     - ideal tee mixing/splitting verified for liquid, mixture and vapor
       streams, positive/negative heat sources and reversed elements;
       stream mass, connection enthalpy, full energy and segment momentum
       balances checked
     - two-static-pressure HEM pipes verified for solved liquid/mixture/vapor
       mass flow, heating/cooling, reversed flow/elements, Darcy/acceleration
       balance and independent low-dp/scaling limits
     - pressure-driven split/rejoin networks verified for symmetric/unequal
       resistance, unequal heating/cooling, all three phase regimes and
       reversed flow/elements; solved distributions, equal path pressure
       drops, connection mixing and full conservation checked;
       configured components, natural-circulation transients and validation remain
     - sealed HEM heating/cooling verifies consistent p-h initial inventories,
       constant mass, U-U_0=q*A*L*t and crossings at both saturation endpoints;
       fixed-step heat-ramp tests verify first-order time convergence,
       analytic continuum/discrete heat input and subcooled transient
       equivalence on five time steps
     - flowing nonbranching HEM inlet-enthalpy/heating steps verify steady
       startup, explicit initial states, outlet response and integrated
       boundary mass/energy fluxes including pressure-endpoint storage;
       small-signal transport time/mesh refinement verifies outlet arrival,
       decreasing front spreading, independent residence-time limit and
       conservation in both directions; large-amplitude steps across both
       saturation boundaries verify independent fixed-time/mesh
       refinement, phase arrivals, narrowing fronts and conservation in
       both directions, with timestep rejection disabled and signed final
       temporal-difference ratios in [0.35,0.75]; norm-minimizing HEM
       transient line search resolves tested condensation startup stalls;
       phase-crossing tee refinement is partly verified below
     - transient ideal tee mixing/splitting verifies steady startup, nodal
       junction storage, whole-network and local mass/energy flux balances,
       enthalpy/heating/cooling steps and both saturation crossings in both
       element orientations; independent time/mesh refinement of mixture
       enthalpy-step and heating/cooling responses verifies sampled connection
       and outgoing enthalpy histories, shrinking successive-grid differences
       and bounded final-time corrections while retaining all storage checks
       - phase-crossing liquid-to-mixture heating time/mesh refinement and
         liquid-to-mixture splitting enthalpy-step time refinement pass in
         both element orientations: 24 additional cases, enthalpy correction
         ratios 0.514--0.622 and bounded sampled phase-arrival changes.
         All original 30 trajectories and 64 mixture-refinement cases pass,
         now also checking every segment's transient momentum balance
       - liquid +200 kJ/kg splitting-step coarse mesh refinement fails:
         N=8/16/32/64 gives a finest junction mean correction of 2576 J/kg
         (limit 2500), and upper-outlet arrival changes from 13.8 to 14.4 s
         (limit 0.4 s). The finer N=32/64/128/256 sequence passes in both
         orientations at unchanged dt=0.025 s and physical limits:
         correction ratios 0.575012--0.788046, largest finest mean
         correction 883.093 J/kg, final corrections zero at printed
         precision; mixture arrivals 5.6/5.8 s at the junction,
         14.8/15.2 s at the upper outlet and 10.4/10.4 s at the lower.
         Retain the finer mesh check; independent time/mesh refinement
         is now verified for this liquid-to-mixture splitting case
       - liquid condensation splitting with h=764 kJ/kg and a -200 kJ/kg
         entering step now completes through 24 s at N=16, dt=0.2 s in
         both orientations. A guarded first-iteration backward-Euler
         cold-inflow transport trial escapes the former pressure-endpoint
         warm-side Newton cycle (frozen norm 75.3667).
         It uses frozen previous masses/current flows and accepts only
         EOS-valid full-residual descent; inventories are reconstructed
         only in the separate trial, never in accepted states.
         The first forced solve converges in 62 iterations below 1e-11;
         final norms are below 2e-12 with zero replay mismatch and all
         balance/momentum limits retained. Module-local regressions check
         both orientations of the formerly failing forcing step.
         Eight further runs verify condensation time refinement at N=16,
         dt=0.1/0.05/0.025/0.0125 s, through 24 s in both orientations.
         Mean-correction ratios are 0.509657--0.536665; finest mean/final
         corrections are at most 296.292/46.4995 J/kg. Sampled liquid
         arrivals change by at most 0.2 s. The coarser time sequence's
         102.619 J/kg upper-outlet final correction exceeds 100 J/kg.
         Mesh refinement at N=8/16/32/64, dt=0.025 s, passes all physical
         and Newton checks but fails accuracy in both orientations:
         upper-outlet finest mean correction 3459.65 J/kg (limit 2500),
         upper arrival 10.0/11.0 s and lower arrival 7.2/7.8 s
         (limit 0.4 s). The finer N=32/64/128/256 sequence now passes
         in both orientations at unchanged dt=0.025 s and physical limits:
         correction ratios 0.591243--0.665946, largest finest mean/final
         corrections 1463.60/0.000848 J/kg; finest liquid arrivals
         4.4/4.4 s at the junction, 11.8/12.2 s at the upper outlet
         and 8.2/8.4 s at the lower outlet. Retain the finer mesh check,
         not the failing coarse one; condensation independent time/mesh
         refinement is verified for this case.
         Other condensation configurations remain open.
       - vapor-endpoint splitting refinement passes both orientations:
         h=2.6 MJ/kg with +300 kJ/kg enters vapor, and h=2.9 MJ/kg
         with -300 kJ/kg enters mixture. Thirty-two runs through 2 s,
         sampled every 0.02 s, independently refine time at N=16,
         dt=0.02/0.01/0.005/0.0025 s and mesh N=8/16/32/64 at dt=0.0025 s.
         Time/mesh ratios are 0.621775--0.756984/0.512423--0.620025;
         finest mean corrections at most 626.840/211.967 J/kg, final
         corrections zero at printed precision. Finest-pair phase arrivals
         coincide: 0.26/0.32/0.28 s into vapor and 0.24/0.28/0.26 s
         into mixture at junction/upper/lower outlets. All physical and
         Newton limits retained. Other vapor mixing/heating/cooling
         configurations remain open, and high-throughput liquid trials
         also exposed Newton failures. No tolerances or physical limits relaxed
     - transient pressure-driven parallel split/rejoin verifies solved flow
       redistribution under pressure, enthalpy, heat-source and resistance
       steps, whole-network and both junction inventories, segment inertia
       and equal total path drops, symmetry and separately solved final
       steady limits in both flow directions and element orientations;
       heated/cooled mixture network time/mesh refinement verifies total
       and branch flows, branch fraction and mixed enthalpy at a common
       transient time on independent grids, with shrinking signed
       corrections and all storage/momentum checks retained;
       phase-crossing network enthalpy/phase-arrival refinement now verified;
       low-quality boiling and condensation flow histories checked in
       time/mesh refinement; benchmark validation remains
       - frozen backward-Euler Newton capture/replay reproduces residuals
         exactly and reports equation/location and direct/reconstructed
         momentum diagnostics; located the condensation reproducer's failure
         at the unforced first step, with energy residuals dominating
       - exact HEM inventory reconstruction once before TS removes the
         steady solve's algebraic errors; fixed nodewise reference energy
         E=U-h_origin*M and timestep-based definition normalization resolve
         subsequent precision/convergence failures without per-step projection
         or relaxing SNES/TS tolerances and physical balance limits
       - independent phase-crossing time/mesh matrix: 64/64 cases pass,
         including all six former condensation failures; liquid-to-mixture,
         mixture-to-liquid, mixture-to-vapor and vapor-to-mixture enthalpy/
         phase-arrival refinements pass in both directions, with history
         correction ratios 0.453--0.809; full matrix enabled in default runner
       - focused module checks cover spatially varying energy origins, BDF,
         unforced startup and coarse-boiling momentum consistency; historical
         frozen failures remain exactly replayable with their originating
         property implementation
       - low-quality flow checks compare every accepted step for total and
         branch-midpoint flows and their fraction; boiling time/mesh and
         condensation mesh corrections shrink, with finest-pair mean/maximum
         corrections below 1%/5% of each initial signal in both directions
       - saturation-crossing Newton safeguard resolves the frozen
         dt=0.00125 s failure at 0.5375 s; both orientations complete 1.2 s.
         Module regression checks every accepted Newton residual through
         0.56 s and exact final replay; the original residual is preserved
         for replay with its originating property implementation.
         Preserve descending full Newton steps: all 64 phase-front cases and
         the retained boiling/condensation-mesh flow checks still pass
       - fine-step momentum diagnosis located definition/EOS roundoff amplified
         twice by density-based flow/inertia reconstruction, including an
         unforced violation at 0.1775 s. Extended-precision IF97 saturation
         inverse and liquid Gibbs evaluation reduce the forward dt=0.000625 s
         full-trajectory momentum maximum below 1e-7. Compensating Newton's
         inventory direction for realizable p-h updates also resolves the
         reversed finest residual-floor stall, without changing equations,
         tolerances or projecting inventories: dt=0.000625 s maxima are
         3.55e-8 forward and 3.90e-8 reversed;
         module checks retain both fine timesteps and both orientations
       - condensation flow-time histories verified at N=8 with
         dt=0.005/0.0025/0.00125/0.000625 s in both directions/orientations:
         mean-correction ratios 0.643--0.765, finest-pair relative mean/
         maximum corrections below 0.43%/3.39%; separate fine-grid regression
         retains all physical and enthalpy/phase-arrival checks. Original
         coarse-grid corrections still grow; no tolerance relaxation or projection
   - add benchmark validation as the implementation matures
     - independent analytic heated-channel energy/onset verification passes:
       L=2 m, p_in=1 MPa, h_in=400 kJ/kg, mdot=0.01 kg/s,
       A=0.01 m2, q=250000 W/m3 gives h(s)=400000+250000*s J/kg
       and boiling onset 1.45073137734 m from tabulated IF97 h_f.
       N=16/32/64/128 in both flow directions/element orientations:
       enthalpy/onset errors halve, finest 1953.12504 J/kg/0.00781250035 m,
       within 2000 J/kg/0.008 m. Mass, full-power and segment momentum
       checks retain 1e-7 limits; pressure stays within 1 Pa of 1 MPa.
       This resolves an analytic energy/onset check, not EOS/pressure
       benchmark or experimental validation of the broader HEM model
     - independent continuum momentum integration verified for an adiabatic
       2 m mixture channel at 1 MPa, h=1.5 MJ/kg, mdot=5/15 kg/s:
       pressure-domain quadrature includes Darcy friction and acceleration,
       with checked IF97 density but no pipe residual/Jacobian.
       Module-local reference regeneration and a second quadrature rule
       validate a 65-station pressure table to 1e-8 Pa.
       Thirty-two N=8/16/32/64 runs in both directions/orientations give
       second-order profile/outlet errors, finest below 0.001 Pa;
       omitting acceleration changes the 15 kg/s outlet by 7895.71 Pa.
       Mass, adiabatic energy and segment momentum checks retain 1e-7
       limits; fixture uses tighter SNES tolerances, not altered defaults.
       Independent EOS/experimental benchmark validation remains open
     - PSBT Phase I, Exercise 1, S1 run 1.2223 now has a source-attributed
       [dedicated benchmark package](tests/oecd-nrc-psbt/README.md)
       with inputs, scripts, results, discussion and separate measured/density-recalculated
       void/quality references from NEA/NSC/R(2015)4 Tables AI-1/AI-2.
       Published geometry, upward flow, operating pressure, inlet
       temperature, mass flux and total power are preserved; f=0.02 is
       an explicit, uncalibrated assumption. The input audit identifies
       the pressure as measured at the inlet and corrects the initial
       outlet-pressure approximation. Eight N=64/128/256/512 runs in both element orientations
       pass physical balances and void refinement: finest correction
       0.00084318366 (limit 0.001), finest HEM void/quality
       0.2438248024/0.04715183141. Void differs from measured 0.311 by
       -0.0671752 and recalculated 0.296 by -0.0521752; these differences
       are reported, not hidden by an experimental acceptance tolerance.
       Numerical convergence is verified; experimental agreement and
       broader independent EOS validation remain open, along with
       assessment of slip/non-equilibrium and the unmeasured friction factor.
       Published total-power/adiabatic assumptions and measurement definitions
       are audited. Independent iapws IF97 checks of both 513-node pressure
       profiles agree to roundoff; PSBT inlet/saturation/mixture reference
       states are retained in module-local property tests.
       Combined pressure/flow/power/temperature input-range analysis now
       solves all 81 three-level combinations at N=512/1024, retaining
       all physical checks. The finest sampled void envelope is
       [0.1682544830,0.3099743896], nominal 0.2434012101, with maximum
       mesh correction 0.000477553. Four-grid regressions retain both
       input-envelope endpoints. This exploratory input box has no assigned
       probability; input distributions/correlations are unavailable.
       It overlaps an illustrative [0.281,0.341] band around measured
       0.311 using the report's initial 0.030 absolute CT uncertainty.
       Recalculated 0.296 is a saturation-density reprocessing of the same
       measurement, not independent data; a shared-pressure sensitivity
       still gives residuals crossing zero. Do not combine density/void
       uncertainties twice or add masking bias as independent random noise.
       Nominal disagreement persists; statistical uncertainty propagation
       and experimental validation require better measurement/input metadata
   - add slip, drift-flux and other advanced closures afterward
 * thermal-hydraulics dump and restart
   - verify equivalence between uninterrupted and restarted transients
 * orthotropic thermal conductivity
 * improved mesh and result interoperability
   - cell data
   - binary VTU
   - robust Gmsh 4.x output
 * alternative mechanical material parameters
   - $\lambda,\mu$
   - $K,\mu$
 * after hardening and verifying the current solvers, consider
   - plasticity
   - CFD
   - FVM

# General things to do

 * `PROGRESS` `ascii_art` `percentage` `norm` 
   - build, KSP, SNES
 * for/while loops?
 * use `DMPlex`?
    - to read non-gmsh meshes?
    - to partition meshes on the fly?
    - allocate matrices?
    - dump states?
    - choose to use it or not
 * `FIT` to mesh-based functions
 * `FIT` taking into account uncertainties
 * extended integration (as in reduced, full, extended)
 * optimize MPI usage
   - variables `mpi_rank`, `mpi_size`,  `memory_total` y `memory_local(rank)`
 * V&V
   - fully document tests
   - section for MMS
 
## Tests

 * use the same documentation strategy from `doc/examples` in `tests`
 * write a `README` and an explanation of each test
 * cell-based mesh writes and integrations
 * more MPI tests

## Optimizations

 * remove if/switch branches (and replace with what?)
 * use ad-hoc matrices instead of `gsl_matrix`?
   - have a contiguous array of memory that stores all the per-element matrices in a row-major order
   - access them using macros `dhdx(row,col)`
   - mind SSE!
   - https://github.com/niswegmann/small-matrix-inverse
 * have compile-time macros that will optimize for
   - speed
   - memory
   - something else
 * create FeenoX flavors with compile-time 
   - problem type (so we can avoid function pointers)
   - problem dimension (so we can hardcode sizes)
   - full or axi-symmetry
   - scalar size (float or double)
   - all elements are of the same type
 * use `MatSetValuesBlocked()`
   
## Wasora keywords

 * `SEMAPHORE` + `SHARED_MEMORY`
 * `READ` / `WRITE`
 * `M4` (MUSTACHE? MACRO?)
 * `SHELL`
 * `HISTORY`
 * `PRINT_FUNCTION PHYSICAL_ENTITY` -> for dumping and reading back BCs
 * `CALL` user routines (check hash of feenox.h)
 
## Wasora-like stuff

 * vector & matrix assignments & DAEs
 * debug mode, line-by-line
   - run `feenox` with an option like `-d` or `--debug` and then present a gdb-like interface with print, and step by step advances
 * trap and handle signit & sigterm

## API

 * Python?
 * Julia?
 * come up with an example in C

## Nice to have

 * ask how to set `OMP_NUM_THREADS=1`
 * logarithmic ranges for `PRINT_FUNCTION`
 * default separator after `TEXT` should be space, after numerical should be tab
 * `PRINT_FUNCTION` with `%f` in between arguments (like `PRINT_VECTOR`)
 * `BLAS` 
   - `BLAS a * b = s   # scalar dot`
   - `BLAS a x b = c   # vector cross`
   - `BLAS A * b = c   # matrix-vector`
   - `BLAS a + b = c   # vector`
   - `BLAS A + B = C   # matrix`
   - `BLAS a - b = c`
   - `BLAS A - B = C`
   
 
## Command-line arguments

 * list symbols with `-l`
 * dump an AST of the parsed input in JSON
 
## Postprocessing output

 * formats
   - xdmf? (needs DMView() and VecView())
   - frd? (to be able to use ccx's post processor... is it worth it?)
   - cgns?
   - med?
 
 * full tensors
 
# Meshes

 * expose the vectors with the node coordinates
 
# PDEs

 * benchmark MPI (read `.msh` with partitioning info first)
 * glue (mortar)
 * investigate `-mpi_linear_solver_server`
 * direct elimination for multi-freedom BCs
 * third-medium contact?

 
## Laplace/Poisson/Helmholtz

 * poisson f = 1, eta = 0
 * helmholtz f = 1, eta = 1
 * investigate `dsyrk()` instead of `dgemmv()` https://stackoverflow.com/questions/47013581/blas-matrix-by-matrix-transpose-multiply
 
## Heat

 * improve parallel runs
 * convection with a separate matrix? think!
 * explain that radiation is better off as an expression
 * same for total heat sources/bcs
 
## Mechanical

 * strain energy for non-linear
 * reactions for non-linear
 * many volumes
   - same models
   - different models
 * compare with other solvers
   - mofem
   - fenicsx
   - ccx
   - code aster
 * examples
 * stresses: count negative jacobians and worst jacobians
 * strain energy density
 * quasi-static: use PETSc's TS
   - if a simple SNES does not converge, convert to TS
   - if $\det{F} \leq 0$, convert to TS
   - `PROBLEM` `AUTO_LOAD_STEPS`

## Modal

 * partially-unconstrained DOFs in arbitrary directions
 
## Neutron

 * current in BCs
 * FVM?
 * allow per-material fission spectrum (it has to be uniform and normalized)

## Thermal hydraulics

 * pseudo TS for steady-state
   - $t \in [0,1]$
   - $c_p = 0$ for heat structures
 
# V & V

 * MMS

# PDEs

 - LBM?
 - Electromagnetism?

