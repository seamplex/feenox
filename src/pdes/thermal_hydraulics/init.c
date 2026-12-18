/*------------ -------------- -------- --- ----- ---   --       -            -
 *  feenox's routines for one-dimensional thermal-hydraulics: initialization
 *
 *  Copyright (C) 2026 Jeremy Theler
 *
 *  This file is part of FeenoX <https://www.seamplex.com/feenox>.
 *
 *  feenox is free software: you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation, either version 3 of the License, or
 *  (at your option) any later version.
 *
 *  FeenoX is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.
 *
 *  You should have received a copy of the GNU General Public License
 *  along with FeenoX.  If not, see <http://www.gnu.org/licenses/>.
 *------------------- ------------  ----    --------  --     -       -         -
 */
#include "feenox.h"
#include "thermal_hydraulics.h"
thermal_hydraulics_t thermal_hydraulics;

int feenox_problem_parse_time_init_thermal_hydraulics(void) {

///kw_pde+PROBLEM+detail  * `thermal_hydraulics` one-dimensional single-phase liquid-water flow in networks of pipes

#ifdef HAVE_PETSC
  // virtual methods
  feenox.pde.parse_bc = feenox_problem_bc_parse_thermal_hydraulics;
  feenox.pde.parse_keyword = feenox_problem_parse_keyword_thermal_hydraulics;
  feenox.pde.parse_write_results = feenox_problem_parse_write_post_thermal_hydraulics;
  feenox.pde.init_before_run = feenox_problem_init_runtime_thermal_hydraulics;
  feenox.pde.solve_pre = feenox_problem_solve_pre_thermal_hydraulics;
  feenox.pde.solve_post = feenox_problem_solve_post_thermal_hydraulics;
  feenox.pde.residual = feenox_problem_residual_thermal_hydraulics;
  feenox.pde.create_jacobian = feenox_problem_create_jacobian_thermal_hydraulics;
  feenox.pde.phi_initial_condition = feenox_problem_initial_condition_thermal_hydraulics;
  feenox.pde.setup_snes = feenox_problem_setup_snes_thermal_hydraulics;
  feenox.pde.setup_ksp = feenox_problem_setup_ksp_thermal_hydraulics;
  feenox.pde.setup_pc = feenox_problem_setup_pc_thermal_hydraulics;
  feenox.pde.setup_ts = feenox_problem_setup_ts_thermal_hydraulics;
  
  // the scalar unknowns live at the nodes
  feenox.mesh.default_field_location = field_location_nodes;
  
  // pipes are topologically 1D but live in 1, 2 or 3D space (default 3D, see the manual)
  feenox.pde.embedded_mesh = 1;
  
  // pressure and a thermal state variable are the primary nodal unknowns
  // the mass flow at the elements is also an unknown but it is not a nodal dof
  feenox.pde.dofs = 2;
  feenox_check_alloc(feenox.pde.unknown_name = calloc(feenox.pde.dofs, sizeof(char *)));
///re_thermal_hydraulics+p+description The pressure field\ $p(x)$ in Pa. This is a primary unknown of the problem.
  feenox_check_alloc(feenox.pde.unknown_name[0] = strdup("p"));
///re_thermal_hydraulics+T+description The temperature field\ $T(x)$ in K. Primary by default, derived from pressure and enthalpy with HEM.
  feenox_check_alloc(feenox.pde.unknown_name[1] = strdup(thermal_hydraulics.hem ? "h" : "T"));
  feenox_call(feenox_problem_define_solutions());
  if (thermal_hydraulics.hem) {
    thermal_hydraulics.h_function = feenox.pde.solution[1];
    feenox_call(feenox_problem_define_solution_function("T", &thermal_hydraulics.T_function, FEENOX_SOLUTION_NOT_GRADIENT));
///re_thermal_hydraulics+quality+description Vapor mass fraction, available with HEM.
    feenox_call(feenox_problem_define_solution_function("quality", &thermal_hydraulics.quality_function, FEENOX_SOLUTION_NOT_GRADIENT));
///re_thermal_hydraulics+void_fraction+description Vapor volume fraction with equal phase velocities, available with HEM.
    feenox_call(feenox_problem_define_solution_function("void_fraction", &thermal_hydraulics.void_fraction_function, FEENOX_SOLUTION_NOT_GRADIENT));
  } else {
    thermal_hydraulics.T_function = feenox.pde.solution[1];
  }

///re_thermal_hydraulics+rho+description The density field\ $\rho(x)$ in kg/m^3. This is a secondary unknown of the problem.
  feenox_call(feenox_problem_define_solution_function("rho", &thermal_hydraulics.rho_function, FEENOX_SOLUTION_NOT_GRADIENT));
///re_thermal_hydraulics+h+description The specific enthalpy field\ $h(x)$ in J/kg. Secondary by default, a primary unknown with HEM.
  if (!thermal_hydraulics.hem) {
    feenox_call(feenox_problem_define_solution_function("h", &thermal_hydraulics.h_function, FEENOX_SOLUTION_NOT_GRADIENT));
  }
///re_thermal_hydraulics+v+description The velocity field\ $v(x)$ in m/s along the direction of the pipe elements, averaged at the nodes.
  feenox_call(feenox_problem_define_solution_function("v", &thermal_hydraulics.v_function, FEENOX_SOLUTION_NOT_GRADIENT));
///re_thermal_hydraulics+mdot+description The mass flow field\ $\dot{m}(x)$ in kg/s along the direction of the pipe elements, averaged at the nodes.
  feenox_call(feenox_problem_define_solution_function("mdot", &thermal_hydraulics.mdot_function, FEENOX_SOLUTION_NOT_GRADIENT));
///pr_thermal_hydraulics+T_0+description Initial fluid temperature as a function of the spatial coordinates.
///pr_thermal_hydraulics+T_0+description For transients, any prescribed initial field skips the t=0 steady solve. Unspecified fluid fields use the boundary-based initial guess.
///pr_thermal_hydraulics+T_0+description A transient with T_0 need not prescribe a temperature or density boundary condition, allowing initially filled circulating loops.
///pr_thermal_hydraulics+p_0+description Initial pressure (Pa), as a function of the spatial coordinates.
///pr_thermal_hydraulics+h_0+description HEM initial specific enthalpy (J/kg), as a function of the spatial coordinates. Mutually exclusive with `T_0`. Evaluated with `p_0` within the checked IF97 domain; mass and internal-energy inventories are initialized consistently.
///pr_thermal_hydraulics+h_0+description Transient HEM supports pipes with ideal shared-node mixing and splitting. With no initial fields it starts from a solved steady state; supplied fields override the boundary-based guess and initialize consistent inventories.
///pr_thermal_hydraulics+v_0+description Initial signed pipe velocity (m/s), evaluated at element centers. Mutually exclusive with `mdot_0`.
///pr_thermal_hydraulics+mdot_0+description Initial signed mass flow (kg/s), evaluated at element centers.
///pr_thermal_hydraulics+T_solid_0+description Initial solid temperature (K), with the radius (rods and tubes) or the transverse distance (plates) as the first argument followed by the spatial coordinates.
///pr_thermal_hydraulics+T_solid_0+description This function initializes every heat structure on its own radial grid.
///pr_thermal_hydraulics+T_solid_0+description If absent with prescribed fluid initial conditions, the solid starts at the local initial fluid temperature.
///pr_thermal_hydraulics+T_solid_0+description Without any initial fields, a coupled steady state initializes the transient.

///va_thermal_hydraulics+g_x+detail The $x$ component of the gravity acceleration vector in m/s^2. Default is zero.
  feenox_check_alloc(thermal_hydraulics.g[0] = feenox_get_or_define_variable_get_ptr("g_x"));
///va_thermal_hydraulics+g_y+detail The $y$ component of the gravity acceleration vector in m/s^2. Default is zero.
///va_thermal_hydraulics+g_y+detail For a network drawn in the $x$-$y$ plane with $y$ pointing upwards set `g_y = -9.81` and `g_z = 0`.
  feenox_check_alloc(thermal_hydraulics.g[1] = feenox_get_or_define_variable_get_ptr("g_y"));
///va_thermal_hydraulics+g_z+detail The $z$ component of the gravity acceleration vector in m/s^2.
///va_thermal_hydraulics+g_z+detail Default is $-9.81$, i.e. $z$ points upwards (as in RELAP-7). Set `g_z = 0` to neglect gravity.
///va_thermal_hydraulics+g_z+detail Gravity enters the momentum equation and the natural-convection part of the default wall heat transfer coefficient.
  feenox_check_alloc(thermal_hydraulics.g[2] = feenox_get_or_define_variable_get_ptr("g_z"));
  feenox_var_value(thermal_hydraulics.g[2]) = -9.81;

///va_thermal_hydraulics+dt_grow_iterations+detail Iteration-based time-step control: the next time step is multiplied by `dt_factor`
///va_thermal_hydraulics+dt_grow_iterations+detail if the nonlinear solver took at most this number of iterations. Default is 3. Must be smaller than `dt_shrink_iterations`.
  feenox_check_alloc(thermal_hydraulics.dt_grow_iterations = feenox_get_or_define_variable_get_ptr("dt_grow_iterations"));
  feenox_var_value(thermal_hydraulics.dt_grow_iterations) = 3;
///va_thermal_hydraulics+dt_shrink_iterations+detail Iteration-based time-step control: the next time step is divided by `dt_factor`
///va_thermal_hydraulics+dt_shrink_iterations+detail if the nonlinear solver took at least this number of iterations. Default is 8.
  feenox_check_alloc(thermal_hydraulics.dt_shrink_iterations = feenox_get_or_define_variable_get_ptr("dt_shrink_iterations"));
  feenox_var_value(thermal_hydraulics.dt_shrink_iterations) = 8;
///va_thermal_hydraulics+dt_factor+detail Iteration-based time-step control: factor by which the time step grows or shrinks.
///va_thermal_hydraulics+dt_factor+detail A step whose nonlinear solve fails is retried with the step divided by this factor. Default is 2. Must be greater than one.
///va_thermal_hydraulics+dt_factor+detail The iteration-based control applies when there is no `TIME_ADAPTATION` and the input does not assign `dt`.
  feenox_check_alloc(thermal_hydraulics.dt_factor = feenox_get_or_define_variable_get_ptr("dt_factor"));
  feenox_var_value(thermal_hydraulics.dt_factor) = 2;

///va_thermal_hydraulics+ts_scale_p+detail Pressure scale in Pa for the local-error-based time-step control (i.e. `TIME_ADAPTATION basic`).
///va_thermal_hydraulics+ts_scale_p+detail The step is accepted if the estimated error in each pressure is below `ts_atol` times this scale,
///va_thermal_hydraulics+ts_scale_p+detail so it should be small compared to the pressure differences that drive the flow. Default is 1000 Pa.
  feenox_check_alloc(thermal_hydraulics.ts_scale_p = feenox_get_or_define_variable_get_ptr("ts_scale_p"));
  feenox_var_value(thermal_hydraulics.ts_scale_p) = 1e3;
///va_thermal_hydraulics+ts_scale_T+detail Temperature scale in K for the local-error-based time-step control, for both the fluid and the heat structures. Default is 1 K.
  feenox_check_alloc(thermal_hydraulics.ts_scale_T = feenox_get_or_define_variable_get_ptr("ts_scale_T"));
  feenox_var_value(thermal_hydraulics.ts_scale_T) = 1;
///va_thermal_hydraulics+ts_scale_mdot+detail Mass-flow scale in kg/s for the local-error-based time-step control.
///va_thermal_hydraulics+ts_scale_mdot+detail The error in each mass flow is compared against `ts_atol` times this scale plus `ts_rtol` times the flow itself.
///va_thermal_hydraulics+ts_scale_mdot+detail Default is zero, meaning the largest mass flow of the initial state but at least 0.01 kg/s.
///va_thermal_hydraulics+ts_scale_mdot+detail Pressures and temperatures do not have a relative tolerance because their zeros are arbitrary
///va_thermal_hydraulics+ts_scale_mdot+detail and the masses and internal energies of the control volumes are not checked because they follow from them.
///va_thermal_hydraulics+ts_scale_mdot+detail The error is measured with the maximum over all the unknowns (`-ts_adapt_wnormtype infinity`).
///va_thermal_hydraulics+ts_scale_mdot+detail For thermal hydraulics, the defaults for `ts_atol` and `ts_rtol` are 0.1 (i.e. 100 Pa, 0.1 K and 10% of the flow scale).
  feenox_check_alloc(thermal_hydraulics.ts_scale_mdot = feenox_get_or_define_variable_get_ptr("ts_scale_mdot"));
  feenox_var_value(thermal_hydraulics.ts_scale_mdot) = 0;
  // with the scales above, ts_atol and ts_rtol are dimensionless so the
  // general default 1e-4 (0.1 Pa and 0.1 mK) is far too tight
  if (feenox.pde.vars.ts_atol != NULL && feenox.pde.vars.ts_rtol != NULL) {
    feenox_var_value(feenox.pde.vars.ts_atol) = 0.1;
    feenox_var_value(feenox.pde.vars.ts_rtol) = 0.1;
  }
  
  // so far, the only fluid is liquid water
  thermal_hydraulics.fluid.name = "water-if97";
  thermal_hydraulics.fluid.state_pT = thermal_hydraulics_if97_state_pT;
  thermal_hydraulics.fluid.saturation = thermal_hydraulics_if97_saturation;
  thermal_hydraulics.fluid.state_ph = thermal_hydraulics_if97_state_ph;
  thermal_hydraulics.fluid.cp = thermal_hydraulics_if97_cp;
  thermal_hydraulics.fluid.mu = thermal_hydraulics_iapws_mu;
  thermal_hydraulics.fluid.k = thermal_hydraulics_if97_k;
  thermal_hydraulics.fluid.beta = thermal_hydraulics_if97_beta;
  thermal_hydraulics.fluid.T_from_p_rho = thermal_hydraulics_if97_T_from_p_rho;
  thermal_hydraulics.fluid.psat = thermal_hydraulics_if97_psat;
  thermal_hydraulics.fluid.T_min = 273.15;
  thermal_hydraulics.fluid.T_max = 623.15;
  
  
#endif
  return FEENOX_OK;
}

int feenox_problem_init_runtime_thermal_hydraulics(void) {
  
#ifdef HAVE_PETSC

  if (thermal_hydraulics.hem && (
      thermal_hydraulics.heat_structures != NULL || thermal_hydraulics.points != NULL)) {
    feenox_push_error_message("HEM supports pipes without heat structures or point components");
    return FEENOX_ERROR;
  }
  
  if (feenox.mpi_size > 1) {
    feenox_push_error_message("thermal_hydraulics cannot be run in parallel (yet)");
    return FEENOX_ERROR;
  }
  
  mesh_t *mesh = feenox.pde.mesh;
  mesh->data_type = data_type_node;
  feenox.pde.spatial_unknowns = mesh->n_nodes;
  feenox.pde.math_type = math_type_nonlinear;
  // the residual is computed directly by the physics so we re-use the
  // generic PETSc drivers with the virtual methods set above
  feenox.pde.solve = (feenox_special_var_value(end_time) > 0) ? feenox_problem_solve_petsc_transient :
                                                                 feenox_problem_solve_petsc_nonlinear;
  
  feenox.pde.has_stiffness = 0;
  feenox.pde.has_mass = 0;
  feenox.pde.has_rhs = 0;
  feenox.pde.has_jacobian = 0;
  
  // initialize distributions
///pr_thermal_hydraulics+A+description Flow area\ $A$ of the pipe (in m^2).
///pr_thermal_hydraulics+A+description If not given, it is computed from the diameter\ $D$ as $\pi D^2/4$.
  feenox_call(feenox_distribution_init(&thermal_hydraulics.A, "A"));
///pr_thermal_hydraulics+D+description Inner diameter\ $D$ of a circular pipe (in m).
///pr_thermal_hydraulics+D+description It is used to compute the flow area and the hydraulic diameter if they are not explicitly given.
  feenox_call(feenox_distribution_init(&thermal_hydraulics.D, "D"));
///pr_thermal_hydraulics+D_h+description Hydraulic diameter\ $D_h$ of the pipe (in m).
///pr_thermal_hydraulics+D_h+description If not given, it is equal to\ $D$, or to $\sqrt{4A/\pi}$ if\ $D$ is not given either.
  feenox_call(feenox_distribution_init(&thermal_hydraulics.D_h, "D_h"));
///pr_thermal_hydraulics+roughness+description Absolute roughness\ $\varepsilon$ of the pipe wall (in m).
///pr_thermal_hydraulics+roughness+description Default is zero (i.e. smooth pipe).
  feenox_call(feenox_distribution_init(&thermal_hydraulics.roughness, "roughness"));
///pr_thermal_hydraulics+f+description Darcy friction factor\ $f$.
///pr_thermal_hydraulics+f+description If not given (or non-positive), it is computed with Churchill's correlation as a function of the
///pr_thermal_hydraulics+f+description Reynolds number and the relative roughness\ $\varepsilon/D_h$.
  feenox_call(feenox_distribution_init(&thermal_hydraulics.f, "f"));
///pr_thermal_hydraulics+K+description Non-negative local loss coefficient on a MATERIAL attached to a physical point shared by at least two pipes. Default is zero.
///pr_thermal_hydraulics+K+description `K_<pipe_group>` overrides `K` for each port belonging to that physical line group. Coefficients follow the actual flow direction, independently of element orientation.
///pr_thermal_hydraulics+K+description Each port contributes a loss `K_port*mdot*abs(mdot)/(2*rho*A_loss^2)`. These losses add across a two-pipe connection; `K=1` applies one coefficient to each port, not one coefficient to the whole connection.
///pr_thermal_hydraulics+A_ref+description Optional positive reference area in m^2 on a physical-point MATERIAL. If absent, local losses use the respective pipe area.
///pr_thermal_hydraulics+A_ref+description A point material containing `K`, `K_<pipe_group>`, or `A_ref` enables the low-Mach junction model. Use `K=0` for an ideal area transition. Unconfigured shared nodes retain the original common-static-pressure model.
///pr_thermal_hydraulics+A_ref+description Junction pressure is a reference static pressure: the common total pressure is `p+M^2/(2*rho*A_j^2)`, with `M=sum(abs(mdot_port))/2` and `A_j=A_ref`, or the smallest attached pipe area if absent.
///pr_thermal_hydraulics+A_ref+description Pipe-port pressures subtract the port velocity head and add an incoming or subtract an outgoing local loss. Static pressures on either side need not equal the point pressure.
///pr_thermal_hydraulics+A_ref+description The junction energy balance includes signed port kinetic-energy fluxes and the kinetic energy stored in its adjacent half elements, which is part of the conserved internal energy and is integrated with the chosen time scheme. The point uses the existing fluid volumes; no extra junction volume or compressible entropy/Riemann junction model is added (see `PUMP` for adding head).
///pr_thermal_hydraulics+A_ref+description Point properties are evaluated at the point coordinates before each solve and can depend on time. Do not prescribe p, v, or mdot at an internal junction point. Overlapping configured point groups are rejected.
///pr_thermal_hydraulics+A_ref+description The JUNCTION primary keyword configures this same model without a point MATERIAL. A PUMP adds directed head and signed hydraulic power to a two-port point; see those keywords.
///pr_thermal_hydraulics+q+description Volumetric power\ $q'''$ (in W/m^3) deposited into the fluid.
///pr_thermal_hydraulics+q+description Default is zero.
  feenox_call(feenox_distribution_init(&thermal_hydraulics.q, "q"));
///pr_thermal_hydraulics+P_h+description Heated perimeter (in m). Default is $4A/D_h$.
///pr_thermal_hydraulics+P_h+description For a circular pipe this is $\pi D$. Set zero for an insulated pipe.
///pr_thermal_hydraulics+P_h+description For a heat structure, the default is `rod_count` times the outer cladding circumference and an explicit value must be positive.
///pr_thermal_hydraulics+P_h+description The default applies separately to each material where `P_h` is absent; an explicit zero is preserved.
  feenox_call(feenox_distribution_init(&thermal_hydraulics.P_h, "P_h"));
///pr_thermal_hydraulics+T_wall+description Specified pipe wall temperature (in K).
///pr_thermal_hydraulics+T_wall+description Adds $h_{wall} P_h (T_{wall}-T)$ per unit length to the energy equation.
///pr_thermal_hydraulics+T_wall+description By default, the coefficient follows the RELAP-7/TRACE single-phase tube correlation:
///pr_thermal_hydraulics+T_wall+description the maximum of laminar (Nu=4.36), corrected Gnielinski, and natural convection.
///pr_thermal_hydraulics+T_wall+description Water conductivity uses IAPWS-2011 with its industrial critical enhancement.
///pr_thermal_hydraulics+T_wall+description Wall boiling and wall thermal inertia are not modeled.
///pr_thermal_hydraulics+T_wall+description Mutually exclusive with `q_wall` on a given pipe; either can be combined with volumetric `q`.
///pr_thermal_hydraulics+T_wall+description Wall properties are evaluated at element centers before each solve (including time-dependent inputs).
///pr_thermal_hydraulics+T_wall+description Each endpoint control volume receives half the element's wall heat, evaluated at that node's fluid state.
///pr_thermal_hydraulics+T_wall+description Inlet `T` or `rho` specifies the entering stream state; the heated inlet control volume can have a different temperature.
  feenox_call(feenox_distribution_init(&thermal_hydraulics.T_wall, "T_wall"));
///pr_thermal_hydraulics+fuel_radius+description Fuel pellet radius (in m) of a `HEAT_STRUCTURE PIPE` fuel rod, given in the channel material. Mandatory and positive.
///pr_thermal_hydraulics+fuel_cells+description Number of radial cells in the fuel of a `HEAT_STRUCTURE PIPE` fuel rod. Mandatory positive integer up to 10000.
///pr_thermal_hydraulics+gap_width+description Width (in m) of the gap of a `HEAT_STRUCTURE PIPE` fuel rod. Default is zero, i.e. no gap.
///pr_thermal_hydraulics+gap_cells+description Number of radial cells in the gap. Default is one if `gap_width` is positive or zero otherwise.
///pr_thermal_hydraulics+clad_width+description Width (in m) of the cladding of a `HEAT_STRUCTURE PIPE` fuel rod. Default is zero, i.e. no cladding.
///pr_thermal_hydraulics+clad_cells+description Number of radial cells in the cladding. Default is one if `clad_width` is positive or zero otherwise.
///pr_thermal_hydraulics+rod_count+description Number of rods represented by a `HEAT_STRUCTURE PIPE`. Default is one. It may be non-integer to represent an equivalent bundle.
///pr_thermal_hydraulics+rod_count+description Rod geometry is constant and must not depend on space or time.
///pr_thermal_hydraulics+hs_power+description Total power (in W) generated in all the rods of a `HEAT_STRUCTURE PIPE`, not power per rod. Mandatory, finite and non-negative.
///pr_thermal_hydraulics+hs_power+description It is uniformly distributed in the fuel and along the channel. It may depend on time but not on space.
///pr_thermal_hydraulics+k+description Thermal conductivity (in W/(m K)) of a heat-structure solid material. Must be a constant.
///pr_thermal_hydraulics+rho_s+description Density (in kg/m^3) of a heat-structure solid material (named `rho_s` so as not to collide with the fluid density `rho`). Must be a constant.
///pr_thermal_hydraulics+cp+description Specific heat capacity (in J/(kg K)) of a heat-structure solid material. Must be a constant.
///pr_thermal_hydraulics+q_wall+description Specified wall heat flux (in W/m^2), positive into the fluid.
///pr_thermal_hydraulics+q_wall+description Adds $q_{wall}P_h$ per unit length. Negative values cool the fluid.
///pr_thermal_hydraulics+q_wall+description Mutually exclusive with `T_wall` on a given pipe. Default is an adiabatic wall.
  feenox_call(feenox_distribution_init(&thermal_hydraulics.q_wall, "q_wall"));
///pr_thermal_hydraulics+h_wall+description Optional prescribed wall heat transfer coefficient (in W/m^2/K).
///pr_thermal_hydraulics+h_wall+description Requires `T_wall` or a `HEAT_STRUCTURE` on the same pipe. For a heat structure it must be positive.
///pr_thermal_hydraulics+h_wall+description Heat structures currently require a prescribed coefficient rather than automatic TRACE convection.
///pr_thermal_hydraulics+h_wall+description Zero disables prescribed-temperature wall heat exchange; heat structures require a positive value. Negative values are invalid.
  feenox_call(feenox_distribution_init(&thermal_hydraulics.h_wall, "h_wall"));
  
  if (thermal_hydraulics.A.defined == 0 && thermal_hydraulics.D.defined == 0) {
    feenox_push_error_message("either the flow area 'A' or the diameter 'D' have to be given");
    return FEENOX_ERROR;
  }
  
  // count the pipes (i.e. one-dimensional elements)
  thermal_hydraulics.n_nodes = mesh->n_nodes;
  thermal_hydraulics.n_pipes = 0;
  for (size_t i = 0; i < mesh->n_elements; i++) {
    if (mesh->element[i].type->dim == 1) {
      if (mesh->element[i].type->nodes != 2) {
        feenox_push_error_message("thermal_hydraulics only supports first-order line elements, element %ld has %d nodes", mesh->element[i].tag, mesh->element[i].type->nodes);
        return FEENOX_ERROR;
      }
      thermal_hydraulics.n_pipes++;
    }
  }
  if (thermal_hydraulics.n_pipes == 0) {
    feenox_push_error_message("mesh does not have any line elements");
    return FEENOX_ERROR;
  }
  
  feenox_check_alloc(thermal_hydraulics.pipes = calloc(thermal_hydraulics.n_pipes, sizeof(th_pipe_t)));
  feenox_check_alloc(thermal_hydraulics.nodes = calloc(thermal_hydraulics.n_nodes, sizeof(th_node_t)));
  
  // MERGE point groups: every point of the group is represented by the
  // first one, so the pipes that end at any of them share a single node
  for (size_t j = 0; j < thermal_hydraulics.n_nodes; j++) {
    thermal_hydraulics.nodes[j].alias = j;
  }
  for (th_point_t *point = thermal_hydraulics.points; point != NULL; point = point->hh.next) {
    if (!point->merge) continue;
    physical_group_t *group = feenox_get_physical_group_ptr(point->group_name, mesh);
    if (group == NULL || group->dimension != 0 || group->n_elements == 0) {
      feenox_push_error_message("%s MERGE needs a non-empty physical point group, not '%s'", point->is_pump ? "PUMP" : "JUNCTION", point->group_name);
      return FEENOX_ERROR;
    }
    size_t representative = mesh->element[group->element[0]].node[0]->index_mesh;
    for (size_t e = 0; e < group->n_elements; e++) {
      size_t j = mesh->element[group->element[e]].node[0]->index_mesh;
      th_node_t *node = &thermal_hydraulics.nodes[j];
      if (node->junction_group != NULL) {
        feenox_push_error_message("node %ld belongs to more than one MERGE point group", mesh->node[j].tag);
        return FEENOX_ERROR;
      }
      node->junction_group = group;
      node->alias = representative;
    }
  }

  // fill the pipe geometry and count the number of pipes per node
  size_t k = 0;
  for (size_t i = 0; i < mesh->n_elements; i++) {
    element_t *e = &mesh->element[i];
    if (e->type->dim == 1) {
      th_pipe_t *pipe = &thermal_hydraulics.pipes[k++];
      pipe->element = e;
      pipe->a = thermal_hydraulics.nodes[e->node[0]->index_mesh].alias;
      pipe->b = thermal_hydraulics.nodes[e->node[1]->index_mesh].alias;
      if (pipe->a == pipe->b) {
        feenox_push_error_message("element %ld has both ends in the same MERGE point group", e->tag);
        return FEENOX_ERROR;
      }
      for (int d = 0; d < 3; d++) {
        pipe->dx[d] = e->node[1]->x[d] - e->node[0]->x[d];
      }
      pipe->L = gsl_hypot3(pipe->dx[0], pipe->dx[1], pipe->dx[2]);
      if (pipe->L <= 0) {
        feenox_push_error_message("element %ld has zero length", e->tag);
        return FEENOX_ERROR;
      }
      thermal_hydraulics.nodes[pipe->a].n_pipes++;
      thermal_hydraulics.nodes[pipe->b].n_pipes++;
    }
  }
  
  // build the node-to-pipe adjacency
  for (size_t j = 0; j < thermal_hydraulics.n_nodes; j++) {
    th_node_t *node = &thermal_hydraulics.nodes[j];
    if (node->alias != j) {
      // merged into another node, it only mirrors its state
      continue;
    }
    if (node->n_pipes == 0) {
      feenox_push_error_message("node %ld does not belong to any pipe", mesh->node[j].tag);
      return FEENOX_ERROR;
    }
    feenox_check_alloc(node->pipe = calloc(node->n_pipes, sizeof(size_t)));
    feenox_check_alloc(node->sign = calloc(node->n_pipes, sizeof(int)));
    node->n_pipes = 0;
  }
  for (k = 0; k < thermal_hydraulics.n_pipes; k++) {
    th_node_t *node_a = &thermal_hydraulics.nodes[thermal_hydraulics.pipes[k].a];
    node_a->pipe[node_a->n_pipes] = k;
    node_a->sign[node_a->n_pipes++] = -1;
    
    th_node_t *node_b = &thermal_hydraulics.nodes[thermal_hydraulics.pipes[k].b];
    node_b->pipe[node_b->n_pipes] = k;
    node_b->sign[node_b->n_pipes++] = +1;
  }
  
  // caches
  feenox_check_alloc(thermal_hydraulics.rho = calloc(thermal_hydraulics.n_nodes, sizeof(double)));
  feenox_check_alloc(thermal_hydraulics.h = calloc(thermal_hydraulics.n_nodes, sizeof(double)));
  
  // the heat structures add their radial temperatures to the global unknowns
  // [ p_0 T_0 ... p_{N-1} T_{N-1} mdot_0 ... mdot_{K-1} M_0 ... M_{N-1} U_0 ... U_{N-1} solid blocks ... ]
  feenox_call(thermal_hydraulics_init_heat_structures());
  feenox.pde.size_global = 4*thermal_hydraulics.n_nodes + thermal_hydraulics.n_pipes + thermal_hydraulics.n_solid_unknowns;
  
  // secondary fields
  feenox_call(feenox_problem_fill_aux_solution(thermal_hydraulics.rho_function));
  if (thermal_hydraulics.hem) {
    feenox_call(feenox_problem_fill_aux_solution(thermal_hydraulics.T_function));
    feenox_call(feenox_problem_fill_aux_solution(thermal_hydraulics.quality_function));
    feenox_call(feenox_problem_fill_aux_solution(thermal_hydraulics.void_fraction_function));
  } else {
    feenox_call(feenox_problem_fill_aux_solution(thermal_hydraulics.h_function));
  }
  feenox_call(feenox_problem_fill_aux_solution(thermal_hydraulics.v_function));
  feenox_call(feenox_problem_fill_aux_solution(thermal_hydraulics.mdot_function));
  
#endif  
  return FEENOX_OK;
}
