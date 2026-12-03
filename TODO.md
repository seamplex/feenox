# Prioritized roadmap

## P0---correctness and error handling

 * restore effective NaN handling
   - implement and test the documented `on_nan` behavior
   - provide clear diagnostics and non-zero termination by default
   - support explicitly-requested continue and suppress modes
   - handle MPI consistently
 * reject non-finite, zero or negative deformation gradients in non-linear mechanics
   - report the element and Gauss point
   - add tests for inverted and collapsed elements
 * fix the evaluation of space-dependent mechanical volumetric forces
   - add a manufactured or analytically-verifiable regression test
 * correct neutron $S_N$ eigenfunction normalization
   - define the intended power or fission-source normalization
   - test it against a benchmark with a known integral

## P1---known defects and regression coverage

 * add a regression test for issue #34 (`hex27` to `hex8` conversion) and close it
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
   - `FLUID` to choose light or heavy water or another fluid
   - `TWO_PHASE_MODEL` to choose the formulation
   - implement a homogeneous-equilibrium or homogeneous-mixture model first
   - add steady-state cases before transient cases
   - test saturated-liquid, saturated-vapor and zero/one-quality limits
   - verify mass, momentum and energy conservation at each increment
   - add benchmark validation as the implementation matures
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
 * `FIT` ranges
 * more MPI tests

## Optimizations

 * remove branches (and replace with what?)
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

 * remove the need of needing an explicit `SOLVE_PROBLEM`
   - detect which variables/functions are PDE outputs and call `solve_problem()` the first time they are needed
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

