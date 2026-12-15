/*------------ -------------- -------- --- ----- ---   --       -            -
 *  feenox's routines for one-dimensional thermal-hydraulics: boundary conditions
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

int feenox_problem_bc_parse_thermal_hydraulics(bc_data_t *bc_data, const char *lhs, char *rhs) {

  // boundary conditions are applied over points (i.e. nodes) at the end of pipes
  // a single BC can have several data, i.e. BC inlet rho=753.632 v=4.43
  
///bc_thermal_hydraulics+p+usage p=<expr>
///bc_thermal_hydraulics+p+desc Fixed pressure (in Pa) at the node, usually an outlet.
///bc_thermal_hydraulics+p+detail Incoming fluid uses the prescribed `T`, `rho` or HEM `h` stream state, or the local nodal state if none is given.
///bc_thermal_hydraulics+p+detail Steady-state problems need at least one `p` or `p0` boundary condition. It cannot be combined with `v` or `mdot` at the same node.
  if (strcmp(lhs, "p") == 0) {
    bc_data->type_phys = BC_TYPE_TH_PRESSURE;

///bc_thermal_hydraulics+p0+usage p0=<expr>
///bc_thermal_hydraulics+p0+desc Reservoir stagnation pressure (in Pa), required together with `T0` at a pipe endpoint.
///bc_thermal_hydraulics+p0+detail Uses the low-Mach relation $p + \rho v^2/2 = p_0$, with the local pipe density and velocity.
///bc_thermal_hydraulics+p0+detail Cannot be combined with `p`, `T`, `rho`, `h`, `v`, or `mdot` at the same node.
  } else if (strcmp(lhs, "p0") == 0) {
    bc_data->type_phys = BC_TYPE_TH_STAGNATION_PRESSURE;

///bc_thermal_hydraulics+T0+usage T0=<expr>
///bc_thermal_hydraulics+T0+desc Reservoir stagnation temperature (in K), required together with `p0` at a pipe endpoint.
///bc_thermal_hydraulics+T0+detail Incoming fluid has static enthalpy $h(p_0,T_0)-v^2/2$, using the local pipe density to compute velocity.
///bc_thermal_hydraulics+T0+detail The boundary stream density is evaluated at the reservoir state $\rho(p_0,T_0)$.
///bc_thermal_hydraulics+T0+detail No reservoir enthalpy is imposed when the flow leaves the domain.
  } else if (strcmp(lhs, "T0") == 0) {
    bc_data->type_phys = BC_TYPE_TH_STAGNATION_TEMPERATURE;
    
///bc_thermal_hydraulics+T+usage T=<expr>
///bc_thermal_hydraulics+T+desc Temperature (in K) of the fluid that enters the domain through the node.
///bc_thermal_hydraulics+T+detail At least one `T`, `rho`, `T0` or HEM `h` is needed, unless the problem is a transient with an initial condition `T_0` or HEM `h_0`. It cannot be combined with `rho`, `h` or `p0` at the same node, and is normally paired with `v`, `mdot`, or `p`.
  } else if (strcmp(lhs, "T") == 0) {
    bc_data->type_phys = BC_TYPE_TH_TEMPERATURE;
    
///bc_thermal_hydraulics+rho+usage rho=<expr>
///bc_thermal_hydraulics+rho+desc Density (in kg/m^3) of the fluid that enters the domain through the node.
///bc_thermal_hydraulics+rho+detail The temperature is computed from the density and the node's pressure. It cannot be combined with `T`, `h`, `T0`, or `p0` at the same node.
  } else if (strcmp(lhs, "rho") == 0) {
    bc_data->type_phys = BC_TYPE_TH_DENSITY;

///bc_thermal_hydraulics+h+usage h=<expr>
///bc_thermal_hydraulics+h+desc Specific static enthalpy (J/kg) of fluid entering through an endpoint, with `TWO_PHASE_MODEL HEM`.
///bc_thermal_hydraulics+h+detail Evaluated with the local pressure; supports liquid, equilibrium mixtures and vapor within the HEM property domain. Pair with `mdot`, `v` or `p`. With `v`, entering density is evaluated at this stream state, not the heated node state.
///bc_thermal_hydraulics+h+detail Mutually exclusive with `T`, `rho`, `T0` or `p0`. Only incoming flow brings the prescribed enthalpy; outgoing flow uses the local nodal enthalpy.
  } else if (strcmp(lhs, "h") == 0) {
    if (!thermal_hydraulics.hem) {
      feenox_push_error_message("enthalpy boundary 'h' requires TWO_PHASE_MODEL HEM");
      return FEENOX_ERROR;
    }
    bc_data->type_phys = BC_TYPE_TH_ENTHALPY;

///bc_thermal_hydraulics+v+usage v=<expr>
///bc_thermal_hydraulics+v+desc Velocity (in m/s) of the fluid entering the domain through the node.
///bc_thermal_hydraulics+v+detail The mass flow is $\dot{m} = \rho \cdot v \cdot A$, where $A$ is the area of the adjacent pipe.
///bc_thermal_hydraulics+v+detail Negative values mean the fluid leaves the domain. It cannot be combined with `mdot`, `p`, or `p0` at the same node.
  } else if (strcmp(lhs, "v") == 0) {
    bc_data->type_phys = BC_TYPE_TH_VELOCITY;

///bc_thermal_hydraulics+mdot+usage mdot=<expr>
///bc_thermal_hydraulics+mdot+desc Mass flow (in kg/s) entering the domain through the node.
///bc_thermal_hydraulics+mdot+detail Negative values mean the fluid leaves the domain. It cannot be combined with `v`, `p`, or `p0` at the same node.
  } else if (strcmp(lhs, "mdot") == 0) {
    bc_data->type_phys = BC_TYPE_TH_MASS_FLOW;
    
  } else {
    feenox_push_error_message("unknown thermal_hydraulics boundary condition '%s'", lhs);
    return FEENOX_ERROR;
  }
  
  if (rhs == NULL) {
    feenox_push_error_message("boundary condition '%s' needs an expression", lhs);
    return FEENOX_ERROR;
  }

  // the BC is evaluated at the beginning of each solve, so we do not use
  // neither set_essential nor set_natural, we just need the expression
  feenox_call(feenox_expression_parse(&bc_data->expr, rhs));
  bc_data->space_dependent = feenox_depends_on_space(bc_data->expr.variables);
  
  return FEENOX_OK;
}
