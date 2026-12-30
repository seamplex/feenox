/*------------ -------------- -------- --- ----- ---   --       -            -
 *  feenox's routines for one-dimensional thermal-hydraulics: solver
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

/*
 Staggered finite-volume scheme (a la RELAP5):
  - each mesh node holds pressure p and temperature T (enthalpy h with HEM)
  - each line element is a flow path with mass flow mdot (positive from node a to node b)
  - each control volume also carries its mass M and internal energy U
    (including the kinetic energy stored in junctions) as algebraic unknowns,
    so the time derivatives are taken on conserved quantities and any
    linear multistep scheme (BEULER by default, BDF, ...) keeps the discrete
    mass and energy balances
 
 Global vector layout (the first 2N entries are FeenoX's nodal dofs):
   [ p_0 T_0 ... p_{N-1} T_{N-1} mdot_0 ... mdot_{K-1} M_0 ... M_{N-1} U_0 ... U_{N-1} solid blocks ... ]
   HEM replaces each T slot with h and evaluates T and rho from (p,h).
   Each heat structure has its own block of N radial temperature columns,
   starting at hs->offset, with hs->nr fuel-gap-clad temperatures per column.
 
 Residuals F(t, x, x_dot) = 0:
   row 2j:     mass balance at node j (or p_j - p_bc if node j has a pressure BC)
   row 2j+1:   energy balance at node j (non-conservative enthalpy form)
   row 2N+k:   momentum balance along pipe k
   row 2N+K+j: M_j = V_j rho(p_j,T_j)
   row 3N+K+j: E_j = U_j - h_origin_j M_j (h_origin is zero outside HEM transients)
*/

#define TH_P(j)      (2*(j))
#define TH_STATE(j)  (2*(j)+1)   // T by default, h with HEM
#define TH_MDOT(k)   (2*thermal_hydraulics.n_nodes + (k))
#define TH_MASS(j)   (2*thermal_hydraulics.n_nodes + thermal_hydraulics.n_pipes + (j))
#define TH_ENERGY(j) (3*thermal_hydraulics.n_nodes + thermal_hydraulics.n_pipes + (j))
#define TH_SOLID(hs,j,i) ((hs)->offset + (j)*(hs)->nr + (i))

// reference densities for steady/default inventory definitions
#define TH_RHO_REF   1e3
#define TH_RHOU_REF  1e9

#ifdef HAVE_PETSC
static int thermal_hydraulics_update(void);
static int thermal_hydraulics_has_initial_fields(void);
static int thermal_hydraulics_update_properties(void);
static int thermal_hydraulics_update_junctions(void);
static double thermal_hydraulics_port_pressure(th_pipe_t *pipe, int side, const PetscScalar *x);
static double thermal_hydraulics_junction_kinetic_energy(size_t j, const PetscScalar *x, double rho);
static int thermal_hydraulics_initial_guess(PetscScalar *x);
static int thermal_hydraulics_branch_flow_guess(PetscScalar *x);
static int thermal_hydraulics_fill_jacobian_pattern(Mat J);
static int thermal_hydraulics_conserved_from_state(PetscScalar *x);
static void thermal_hydraulics_inventory_scales(th_node_t *node, double *mass, double *energy);
static int thermal_hydraulics_property_defined(distribution_t *property, int group);
static double thermal_hydraulics_wall_coefficient(th_pipe_t *pipe, double p, double T, double mdot);
static int thermal_hydraulics_init_heat_structure(th_heat_structure_t *hs);
static int thermal_hydraulics_init_exchanger(th_heat_structure_t *hs);
static int thermal_hydraulics_update_heat_structure(th_heat_structure_t *hs);
static int thermal_hydraulics_set_initial_conditions(PetscScalar *x);
static expr_t *thermal_hydraulics_material_expression(material_t *material, const char *name);
static double thermal_hydraulics_radial_weight(th_heat_structure_t *hs, size_t i, int side);
static double thermal_hydraulics_interface_heat(th_heat_structure_t *hs, size_t j, int side, const PetscScalar *x);
static int thermal_hydraulics_solid_residual(th_heat_structure_t *hs, const PetscScalar *x, const PetscScalar *x_dot, PetscScalar *r);
static int thermal_hydraulics_residual_arrays(const PetscScalar *x, const PetscScalar *x_dot, PetscScalar *r, int *domain_error);
static int thermal_hydraulics_state(const PetscScalar *x, size_t j, th_hem_state_t *state);
static int thermal_hydraulics_liquid_state(double p, double T, th_state_t *state);
static int thermal_hydraulics_hem_scope(void);
typedef struct {
  TS ts;
  char path[PETSC_MAX_PATH_LEN];
  Vec older, previous, initial, initial_dot;
  PetscReal previous_time, previous_dt;
  PetscInt iteration;
} th_snapshot_t;
static th_snapshot_t *thermal_hydraulics_snapshot_active;
static int thermal_hydraulics_snapshot_write(th_snapshot_t *snapshot, double t, Vec x, Vec x_dot, Vec r);
static int thermal_hydraulics_snapshot_replay(const char *path);
static PetscErrorCode thermal_hydraulics_snapshot_monitor(SNES snes, PetscInt iteration, PetscReal norm, void *ctx);
#if PETSC_VERSION_LT(3,25,0)
static PetscErrorCode thermal_hydraulics_snapshot_destroy(void **ctx);
#else
static PetscErrorCode thermal_hydraulics_snapshot_destroy(PetscCtxRt arg);
#endif
#endif

// the heat structures need the pipes and add unknowns to the global vector,
// so they are initialized at init time (before the global objects are created)
int thermal_hydraulics_init_heat_structures(void) {
#ifdef HAVE_PETSC
  for (th_heat_structure_t *hs = thermal_hydraulics.heat_structures; hs != NULL; hs = hs->hh.next) {
    if (hs->nr == 0) {
      hs->offset = 4*thermal_hydraulics.n_nodes + thermal_hydraulics.n_pipes + thermal_hydraulics.n_solid_unknowns;
      feenox_call(thermal_hydraulics_init_heat_structure(hs));
      thermal_hydraulics.n_solid_unknowns += thermal_hydraulics.n_nodes*hs->nr;
    }
  }
#endif
  return FEENOX_OK;
}

// called before each solve: evaluate properties and BCs (they might depend on time)
// and compute the initial guess the first time
int feenox_problem_solve_pre_thermal_hydraulics(void) {
#ifdef HAVE_PETSC
  thermal_hydraulics.transient = (feenox_special_var_value(in_static) == 0 && feenox_special_var_value(end_time) > 0);
  feenox_call(thermal_hydraulics_update());
  if (thermal_hydraulics.hem) {
    feenox_call(thermal_hydraulics_hem_scope());
  }
  
  if (thermal_hydraulics.guessed == 0) {
    PetscScalar *x = NULL;
    petsc_call(VecGetArray(feenox.pde.phi, &x));
    int error = thermal_hydraulics_initial_guess(x);
    if (error == FEENOX_OK) {
      error = thermal_hydraulics_conserved_from_state(x);
    }
    petsc_call(VecRestoreArray(feenox.pde.phi, &x));
    feenox_call(error);
    thermal_hydraulics.guessed = 1;
  }
  char replay[PETSC_MAX_PATH_LEN];
  PetscBool replay_given = PETSC_FALSE;
  petsc_call(PetscOptionsGetString(NULL, NULL, "-thermal_hydraulics_replay", replay, sizeof(replay), &replay_given));
  if (replay_given) {
    feenox_call(thermal_hydraulics_snapshot_replay(replay));
    feenox_polite_exit(EXIT_SUCCESS);
  }
#endif
  return FEENOX_OK;
}

#ifdef HAVE_PETSC
static int thermal_hydraulics_state(const PetscScalar *x, size_t j, th_hem_state_t *state) {
  if (thermal_hydraulics.hem) {
    return thermal_hydraulics.fluid.state_ph(x[TH_P(j)], x[TH_STATE(j)], state);
  }
  *state = (th_hem_state_t){.state = thermal_hydraulics.fluid.state_pT(x[TH_P(j)], x[TH_STATE(j)])};
  return FEENOX_OK;
}

static int thermal_hydraulics_liquid_state(double p, double T, th_state_t *state) {
  if (thermal_hydraulics.hem) {
    th_saturation_t saturation;
    feenox_call(thermal_hydraulics.fluid.saturation(p, &saturation));
    if (!isfinite(T) || T < thermal_hydraulics.fluid.T_min || T >= saturation.liquid.T) {
      feenox_push_error_message("HEM temperature/density boundary states and guesses require subcooled liquid: T=%g K, p=%g Pa", T, p);
      return FEENOX_ERROR;
    }
  }
  *state = thermal_hydraulics.fluid.state_pT(p, T);
  if (thermal_hydraulics.hem && (!isfinite(state->rho) || state->rho <= 0 || !isfinite(state->h))) {
    feenox_push_error_message("invalid HEM liquid state at p=%g Pa, T=%g K", p, T);
    return FEENOX_ERROR;
  }
  return FEENOX_OK;
}

static int thermal_hydraulics_hem_scope(void) {
  for (size_t j = 0; j < thermal_hydraulics.n_nodes; j++) {
    th_node_t *node = &thermal_hydraulics.nodes[j];
    if (node->junction_group != NULL || node->has_p0 || node->has_T0 ||
        (node->n_pipes != 1 && (node->has_p || node->has_T || node->has_rho || node->has_h || node->has_v || node->has_mdot))) {
      feenox_push_error_message("HEM supports only endpoint p, T, rho, h, v and mdot boundaries, without junction or stagnation models");
      return FEENOX_ERROR;
    }
    if (node->has_p) {
      th_saturation_t saturation;
      feenox_call(thermal_hydraulics.fluid.saturation(node->p_bc, &saturation));
    }
    if ((node->has_T && !isfinite(node->T_bc)) ||
        (node->has_h && !isfinite(node->h_bc)) ||
        (node->has_rho && (!isfinite(node->rho_bc) || node->rho_bc <= 0)) ||
        (node->has_v && !isfinite(node->v_bc)) ||
        (node->has_mdot && !isfinite(node->mdot_bc))) {
      feenox_push_error_message("HEM boundary values must be finite and density must be positive");
      return FEENOX_ERROR;
    }
  }
  return FEENOX_OK;
}

// properties and BCs evaluated at the current time
static int thermal_hydraulics_update(void) {
  feenox_call(thermal_hydraulics_update_properties());
  for (th_heat_structure_t *hs = thermal_hydraulics.heat_structures; hs != NULL; hs = hs->hh.next) {
    feenox_call(thermal_hydraulics_update_heat_structure(hs));
  }
  thermal_hydraulics.t_properties = feenox_special_var_value(t);
  return FEENOX_OK;
}

// transient problems with any initial field skip the t=0 steady solve
static int thermal_hydraulics_has_initial_fields(void) {
  return feenox_special_var_value(end_time) > 0 &&
         (feenox_get_function_ptr("p_0") != NULL || feenox_get_function_ptr("T_0") != NULL ||
          feenox_get_function_ptr("h_0") != NULL ||
          feenox_get_function_ptr("mdot_0") != NULL || feenox_get_function_ptr("v_0") != NULL ||
          feenox_get_function_ptr("T_solid_0") != NULL);
}

int feenox_problem_initial_condition_thermal_hydraulics(Vec phi, int *given) {
  *given = thermal_hydraulics_has_initial_fields();
  if (*given == 0) {
    return FEENOX_OK;
  }
  
  // unspecified fields keep the initial guess
  PetscScalar *x = NULL;
  petsc_call(VecGetArray(phi, &x));
  int error = thermal_hydraulics_set_initial_conditions(x);
  if (error == FEENOX_OK) {
    error = thermal_hydraulics_conserved_from_state(x);
  }
  petsc_call(VecRestoreArray(phi, &x));
  return error;
}

static void thermal_hydraulics_inventory_scales(th_node_t *node, double *mass, double *energy) {
  if (thermal_hydraulics.conserved_dt > 0) {
    // Definition errors become rates when differenced; scale them with the balances.
    *mass = thermal_hydraulics.mdot_ref*thermal_hydraulics.conserved_dt;
    *energy = *mass*thermal_hydraulics.h_ref;
  } else {
    *mass = node->V*TH_RHO_REF;
    *energy = node->V*TH_RHOU_REF;
  }
}

// mass and reference internal energy consistent with the nodal state
static int thermal_hydraulics_conserved_from_state(PetscScalar *x) {
  for (size_t j = 0; j < thermal_hydraulics.n_nodes; j++) {
    th_node_t *node = &thermal_hydraulics.nodes[j];
    if (node->alias != j) {
      x[TH_MASS(j)] = 0;
      x[TH_ENERGY(j)] = 0;
      continue;
    }
    th_hem_state_t evaluated;
    feenox_call(thermal_hydraulics_state(x, j, &evaluated));
    th_state_t state = evaluated.state;
    x[TH_MASS(j)] = node->V*state.rho;
    x[TH_ENERGY(j)] = node->V*(state.rho*(state.h-node->h_origin) - state.p) +
                      thermal_hydraulics_junction_kinetic_energy(j, x, state.rho);
  }
  return FEENOX_OK;
}

static PetscErrorCode thermal_hydraulics_cold_inflow_precheck(SNES snes, Vec X, Vec Y, Vec trial, Vec residual, PetscBool *changed) {
  PetscInt iteration;
  PetscBool beuler;
  petsc_call(SNESGetIterationNumber(snes, &iteration));
  if (iteration != 0) return PETSC_SUCCESS;
  petsc_call(PetscObjectTypeCompare((PetscObject)feenox.pde.ts, TSBEULER, &beuler));
  if (!beuler) return PETSC_SUCCESS;

  Vec previous, function;
  PetscReal dt;
  petsc_call(TSGetSolution(feenox.pde.ts, &previous));
  petsc_call(TSGetTimeStep(feenox.pde.ts, &dt));
  petsc_call(SNESGetFunction(snes, &function, NULL, NULL));
  petsc_call(VecCopy(X, trial));
  const PetscScalar *x, *y, *old, *f;
  PetscScalar *candidate;
  petsc_call(VecGetArrayRead(X, &x));
  petsc_call(VecGetArrayRead(Y, &y));
  petsc_call(VecGetArrayRead(previous, &old));
  petsc_call(VecGetArrayRead(function, &f));
  petsc_call(VecGetArray(trial, &candidate));
  PetscBool proposed = PETSC_FALSE;
  int error = FEENOX_OK;
  for (size_t j = 0; j < thermal_hydraulics.n_nodes && error == FEENOX_OK; j++) {
    th_node_t *node = &thermal_hydraulics.nodes[j];
    if (node->alias != j || !node->has_p || node->has_p0 || !node->has_h ||
        node->n_pipes != 1 || node->junction_group != NULL ||
        y[TH_STATE(j)] >= 0 || f[TH_STATE(j)] >= 0) continue;
    th_saturation_t saturation;
    error = thermal_hydraulics.fluid.saturation(x[TH_P(j)], &saturation);
    if (error != FEENOX_OK) break;
    if (x[TH_STATE(j)] <= saturation.liquid.h || x[TH_STATE(j)] >= saturation.vapor.h ||
        node->h_bc >= saturation.liquid.h) continue;
    double entering = -node->sign[0]*x[TH_MDOT(node->pipe[0])];
    if (entering <= 0 || old[TH_MASS(j)] <= 0) continue;
    // Frozen-mass inflow mixing supplies a cold-side alternative to a warm Newton step.
    double fraction = dt/(dt+old[TH_MASS(j)]/entering);
    double h = old[TH_STATE(j)]+fraction*(node->h_bc-old[TH_STATE(j)]);
    if (h >= saturation.liquid.h) continue;
    proposed = PETSC_TRUE;
  }
  if (proposed && error == FEENOX_OK) {
    // Transport the cold inflow through the coupled cells, not only the endpoint.
    for (size_t sweep = 0; sweep < thermal_hydraulics.n_nodes; sweep++) {
      for (size_t j = 0; j < thermal_hydraulics.n_nodes; j++) {
        th_node_t *node = &thermal_hydraulics.nodes[j];
        if (node->alias != j) continue;
        double weight = old[TH_MASS(j)]/dt;
        double heat = weight*old[TH_STATE(j)]+node->Q;
        double net_in = 0;
        for (size_t i = 0; i < node->n_pipes; i++) {
          size_t k = node->pipe[i];
          th_pipe_t *pipe = &thermal_hydraulics.pipes[k];
          size_t other = thermal_hydraulics.nodes[pipe->a == j ? pipe->b : pipe->a].alias;
          double inflow = node->sign[i]*x[TH_MDOT(k)];
          double transport = fmax(inflow, 0)+TH_EPSILON_MDOT;
          net_in += inflow;
          weight += transport;
          heat += transport*candidate[TH_STATE(other)];
        }
        if (node->has_h && net_in < 0) {
          weight -= net_in;
          heat -= net_in*node->h_bc;
        }
        candidate[TH_STATE(j)] = heat/weight;
        if (node->has_p) candidate[TH_P(j)] = node->p_bc;
      }
    }
    for (size_t j = 0; j < thermal_hydraulics.n_nodes; j++) {
      size_t alias = thermal_hydraulics.nodes[j].alias;
      if (alias != j) {
        candidate[TH_P(j)] = candidate[TH_P(alias)];
        candidate[TH_STATE(j)] = candidate[TH_STATE(alias)];
      }
    }
  }
  petsc_call(VecRestoreArray(trial, &candidate));
  petsc_call(VecRestoreArrayRead(function, &f));
  petsc_call(VecRestoreArrayRead(previous, &old));
  petsc_call(VecRestoreArrayRead(Y, &y));
  petsc_call(VecRestoreArrayRead(X, &x));
  feenox_call(error);
if (proposed) {
    PetscReal norm, trial_norm = PETSC_INFINITY;
    PetscBool domain_error = PETSC_FALSE;
    petsc_call(SNESGetFunctionNorm(snes, &norm));
    petsc_call(SNESComputeFunction(snes, trial, residual));
#if PETSC_VERSION_GE(3,25,0)
    petsc_call(VecNorm(residual, NORM_2, &trial_norm));
    domain_error = PetscIsInfOrNanReal(trial_norm);
#else
    petsc_call(SNESGetFunctionDomainError(snes, &domain_error));
#endif
    if (!domain_error) {
      petsc_call(VecGetArray(trial, &candidate));
      error = thermal_hydraulics_conserved_from_state(candidate);
      petsc_call(VecRestoreArray(trial, &candidate));
      feenox_call(error);
      petsc_call(SNESComputeFunction(snes, trial, residual));
#if PETSC_VERSION_GE(3,25,0)
      petsc_call(VecNorm(residual, NORM_2, &trial_norm));
      domain_error = PetscIsInfOrNanReal(trial_norm);
#else
      petsc_call(SNESGetFunctionDomainError(snes, &domain_error));
      if (!domain_error) petsc_call(VecNorm(residual, NORM_2, &trial_norm));
#endif
    }
    if (!domain_error && isfinite(trial_norm) && trial_norm < norm) {
      petsc_call(VecWAXPY(Y, -1, trial, X));
      *changed = PETSC_TRUE;
    }
  }
  return PETSC_SUCCESS;
}

static PetscErrorCode thermal_hydraulics_newton_precheck(SNESLineSearch ls, Vec X, Vec Y, PetscBool *changed, void *ctx) {
  *changed = PETSC_FALSE;
  if (feenox_special_var_value(in_static)) return PETSC_SUCCESS;

  SNES snes;
  Mat jacobian;
  Vec rounding, response;
  petsc_call(SNESLineSearchGetSNES(ls, &snes));
  petsc_call(SNESGetJacobian(snes, &jacobian, NULL, NULL, NULL));
  petsc_call(SNESLineSearchGetVecs(ls, NULL, NULL, NULL, &rounding, &response));
  petsc_call(VecSet(rounding, 0));
  const PetscScalar *base, *direction;
  PetscScalar *correction;
  petsc_call(VecGetArrayRead(X, &base));
  petsc_call(VecGetArrayRead(Y, &direction));
  petsc_call(VecGetArray(rounding, &correction));
  for (size_t j = 0; j < thermal_hydraulics.n_nodes; j++) {
    for (int d = 0; d < 2; d++) {
      size_t i = 2*j+d;
      correction[i] = (base[i]-(base[i]-direction[i]))-direction[i];
      if (correction[i] != 0) *changed = PETSC_TRUE;
    }
  }
  petsc_call(VecRestoreArray(rounding, &correction));
  petsc_call(VecRestoreArrayRead(Y, &direction));
  petsc_call(VecRestoreArrayRead(X, &base));
  petsc_call(MatMult(jacobian, rounding, response));
  petsc_call(VecAXPY(Y, 1, rounding));
  petsc_call(VecGetArrayRead(response, &direction));
  petsc_call(VecGetArray(Y, &correction));
  for (size_t j = 0; j < thermal_hydraulics.n_nodes; j++) {
    double mass, energy;
    thermal_hydraulics_inventory_scales(&thermal_hydraulics.nodes[j], &mass, &energy);
    // Keep the linearized definitions consistent with representable p-h updates.
    correction[TH_MASS(j)] -= mass*direction[TH_MASS(j)];
    correction[TH_ENERGY(j)] -= energy*direction[TH_ENERGY(j)];
  }
  petsc_call(VecRestoreArray(Y, &correction));
  petsc_call(VecRestoreArrayRead(response, &direction));
  petsc_call(thermal_hydraulics_cold_inflow_precheck(snes, X, Y, rounding, response, changed));

  const PetscScalar *x = NULL, *y = NULL;
  petsc_call(VecGetArrayRead(X, &x));
  petsc_call(VecGetArrayRead(Y, &y));
  double limit = 1;
  int error = FEENOX_OK;
  for (size_t j = 0; j < thermal_hydraulics.n_nodes && error == FEENOX_OK; j++) {
    if (thermal_hydraulics.nodes[j].alias != j) continue;
    th_saturation_t start, end;
    error = thermal_hydraulics.fluid.saturation(x[TH_P(j)], &start);
    if (error != FEENOX_OK) break;
    double trial_limit = limit;
    int error_level = feenox.error_level;
    if (thermal_hydraulics.fluid.saturation(x[TH_P(j)]-trial_limit*y[TH_P(j)], &end) != FEENOX_OK) {
      // As in the residual, leave out-of-domain trial rejection to the line search.
      while (feenox.error_level > error_level) feenox_pop_error_message();
      continue;
    }
    for (int phase = 0; phase < 2 && error == FEENOX_OK; phase++) {
      double initial = x[TH_STATE(j)]-(phase == 0 ? start.liquid.h : start.vapor.h);
      double final = x[TH_STATE(j)]-trial_limit*y[TH_STATE(j)]-(phase == 0 ? end.liquid.h : end.vapor.h);
      if (initial*final >= 0) continue;
      double low = 0, high = trial_limit;
      for (int i = 0; i < 48; i++) {
        double step = (low+high)/2;
        th_saturation_t saturation;
        error = thermal_hydraulics.fluid.saturation(x[TH_P(j)]-step*y[TH_P(j)], &saturation);
        if (error != FEENOX_OK) break;
        double value = x[TH_STATE(j)]-step*y[TH_STATE(j)]-
                       (phase == 0 ? saturation.liquid.h : saturation.vapor.h);
        if (initial*value > 0) low = step;
        else high = step;
      }
      // Cross the kink before rebuilding the EOS Jacobian, rather than pinning a phase.
      // Do not collapse the direction when an iterate is already at saturation.
      if (high > sqrt(DBL_EPSILON)) limit = fmin(limit, 1.1*high);
    }
  }
  petsc_call(VecRestoreArrayRead(Y, &y));
  petsc_call(VecRestoreArrayRead(X, &x));
  feenox_call(error);
  if (limit < 1) {
    Vec trial, residual;
    PetscReal norm, trial_norm = PETSC_INFINITY;
    PetscBool domain_error = PETSC_FALSE;
    petsc_call(SNESLineSearchGetVecs(ls, NULL, NULL, NULL, &trial, &residual));
    petsc_call(SNESGetFunctionNorm(snes, &norm));
    petsc_call(VecWAXPY(trial, -1, Y, X));
    petsc_call(SNESComputeFunction(snes, trial, residual));
#if PETSC_VERSION_GE(3,25,0)
    petsc_call(VecNorm(residual, NORM_2, &trial_norm));
    domain_error = PetscIsInfOrNanReal(trial_norm);
#else
    petsc_call(SNESGetFunctionDomainError(snes, &domain_error));
#endif
    if (!domain_error) petsc_call(VecNorm(residual, NORM_2, &trial_norm));
    // Keep a descending full Newton step, even when it crosses saturation.
    if (domain_error || !isfinite(trial_norm) || trial_norm >= norm) {
      petsc_call(VecScale(Y, limit));
      *changed = PETSC_TRUE;
    }
  }
  return PETSC_SUCCESS;
}

int feenox_problem_setup_snes_thermal_hydraulics(SNES snes) {
  if (thermal_hydraulics.hem && feenox_special_var_value(end_time) > 0 && feenox.pde.ls_type == NULL) {
    // Condensation can reverse a pipe flow during Newton iteration; backtracking
    // can stall at the upwind kink instead of searching across it.
    SNESLineSearch ls;
    petsc_call(SNESGetLineSearch(snes, &ls));
#if PETSC_VERSION_LT(3,24,0)
    petsc_call(SNESLineSearchSetType(ls, SNESLINESEARCHL2));
#else
    petsc_call(SNESLineSearchSetType(ls, SNESLINESEARCHSECANT));
#endif
    petsc_call(SNESLineSearchSetPreCheck(ls, thermal_hydraulics_newton_precheck, NULL));
  }
  if (feenox.pde.ts != NULL) {
    char path[PETSC_MAX_PATH_LEN];
    PetscBool given = PETSC_FALSE;
    petsc_call(PetscOptionsGetString(NULL, NULL, "-thermal_hydraulics_snapshot", path, sizeof(path), &given));
    if (given) {
      if (!thermal_hydraulics.hem || feenox.mpi_size != 1 || thermal_hydraulics.n_solid_unknowns != 0 || path[0] == '\0') {
        feenox_push_error_message("thermal-hydraulics snapshots require serial HEM without heat structures and a nonempty path");
        return FEENOX_ERROR;
      }
      th_snapshot_t *snapshot = NULL;
      feenox_check_alloc(snapshot = calloc(1, sizeof(*snapshot)));
      snapshot->ts = feenox.pde.ts;
      snprintf(snapshot->path, sizeof(snapshot->path), "%s", path);
      petsc_call(SNESMonitorSet(snes, thermal_hydraulics_snapshot_monitor, snapshot, thermal_hydraulics_snapshot_destroy));
    }
  }
  return FEENOX_OK;
}

// the system is small and the diagonal has zeros (the mass equations do not
// depend on the nodal pressure) so we go for a direct solver unless asked otherwise
int feenox_problem_setup_ksp_thermal_hydraulics(KSP ksp) {
  if (feenox.pde.ksp_type == NULL) {
    petsc_call(KSPSetType(ksp, KSPPREONLY));
  }
  return FEENOX_OK;
}

int feenox_problem_setup_pc_thermal_hydraulics(PC pc) {
  if (feenox.pde.ksp_type == NULL && feenox.pde.pc_type == NULL) {
    petsc_call(PCSetType(pc, PCLU));
#ifdef PETSC_HAVE_MUMPS
    petsc_call(PCFactorSetMatSolverType(pc, MATSOLVERMUMPS));
#else
    petsc_call(PCFactorReorderForNonzeroDiagonal(pc, 1e-12));
#endif
  }
  return FEENOX_OK;
}

// iteration-based step control (as RELAP-7/MOOSE's IterationAdaptiveDT):
// the step grows while newton converges easily and shrinks when it struggles,
// failed steps are retried with half the step. an input that assigns dt in
// every step (i.e. dt = 0.1) dictates a fixed step that overrides this choice
// the thresholds and the factor are the special variables
// dt_grow_iterations, dt_shrink_iterations and dt_factor
PetscErrorCode thermal_hydraulics_ts_post_step(TS ts) {
  // only if PETSc is not adapting the step on its own (i.e. -ts_adapt_type basic)
  TSAdapt adapt;
  TSAdaptType adapt_type;
  petsc_call(TSGetAdapt(ts, &adapt));
  petsc_call(TSAdaptGetType(adapt, &adapt_type));
  if (strcmp(adapt_type, TSADAPTNONE) != 0) {
    return PETSC_SUCCESS;
  }

  SNES snes = NULL;
  PetscInt its = 0;
  PetscReal dt = 0;
  petsc_call(TSGetSNES(ts, &snes));
  petsc_call(SNESGetIterationNumber(snes, &its));
  petsc_call(TSGetTimeStep(ts, &dt));
  double factor = feenox_var_value(thermal_hydraulics.dt_factor);
  if (its <= feenox_var_value(thermal_hydraulics.dt_grow_iterations)) {
    dt *= factor;
  } else if (its >= feenox_var_value(thermal_hydraulics.dt_shrink_iterations)) {
    dt /= factor;
  }
  if (feenox_special_var_value(max_dt) > 0 && dt > feenox_special_var_value(max_dt)) {
    dt = feenox_special_var_value(max_dt);
  }
  if (feenox_special_var_value(min_dt) > 0 && dt < feenox_special_var_value(min_dt)) {
    dt = feenox_special_var_value(min_dt);
  }
  petsc_call(TSSetTimeStep(ts, dt));
  return PETSC_SUCCESS;
}

// per-unknown tolerances for the local-error-based step control: absolute
// errors scaled with physical references for p and T (their zeros are
// arbitrary so no relative tolerance), absolute plus relative for mdot and
// nothing for M and U which are determined by p and T
int thermal_hydraulics_set_tolerances(TS ts) {
  double atol = feenox_var_value(feenox.pde.vars.ts_atol);
  double rtol = feenox_var_value(feenox.pde.vars.ts_rtol);
  double scale_p = feenox_var_value(thermal_hydraulics.ts_scale_p);
  double scale_T = feenox_var_value(thermal_hydraulics.ts_scale_T);
  double scale_mdot = feenox_var_value(thermal_hydraulics.ts_scale_mdot);
  if (scale_p <= 0 || scale_T <= 0 || scale_mdot < 0) {
    feenox_push_error_message("ts_scale_p and ts_scale_T have to be positive and ts_scale_mdot non-negative");
    return FEENOX_ERROR;
  }

  const PetscScalar *x = NULL;
  petsc_call(VecGetArrayRead(feenox.pde.phi, &x));
  if (scale_mdot == 0) {
    scale_mdot = 1e-2;
    for (size_t k = 0; k < thermal_hydraulics.n_pipes; k++) {
      if (fabs(x[TH_MDOT(k)]) > scale_mdot) {
        scale_mdot = fabs(x[TH_MDOT(k)]);
      }
    }
  }
  petsc_call(VecRestoreArrayRead(feenox.pde.phi, &x));

  Vec vatol, vrtol;
  petsc_call(VecDuplicate(feenox.pde.phi, &vatol));
  petsc_call(VecDuplicate(feenox.pde.phi, &vrtol));
  PetscScalar *a = NULL;
  PetscScalar *r = NULL;
  petsc_call(VecGetArray(vatol, &a));
  petsc_call(VecGetArray(vrtol, &r));
  // the solids (and anything else) are temperatures
  for (PetscInt i = 0; i < feenox.pde.size_global; i++) {
    a[i] = atol*scale_T;
    r[i] = 0;
  }
  for (size_t j = 0; j < thermal_hydraulics.n_nodes; j++) {
    a[TH_P(j)] = atol*scale_p;
    a[TH_STATE(j)] = atol*scale_T;
    a[TH_MASS(j)] = PETSC_MAX_REAL;
    a[TH_ENERGY(j)] = PETSC_MAX_REAL;
  }
  for (size_t k = 0; k < thermal_hydraulics.n_pipes; k++) {
    a[TH_MDOT(k)] = atol*scale_mdot;
    r[TH_MDOT(k)] = rtol;
  }
  petsc_call(VecRestoreArray(vatol, &a));
  petsc_call(VecRestoreArray(vrtol, &r));
  // keep the scalar tolerances, only the per-unknown vectors are set
#if PETSC_VERSION_LT(3,22,0)
  // before 3.22 PETSC_CURRENT did not exist and PETSC_DECIDE meant "leave unchanged"
  petsc_call(TSSetTolerances(ts, PETSC_DECIDE, vatol, PETSC_DECIDE, vrtol));
#else
  petsc_call(TSSetTolerances(ts, PETSC_CURRENT, vatol, PETSC_CURRENT, vrtol));
#endif
  petsc_call(VecDestroy(&vatol));
  petsc_call(VecDestroy(&vrtol));

  // a large error in a single place should not be averaged out
  PetscBool set = PETSC_FALSE;
  petsc_call(PetscOptionsHasName(NULL, NULL, "-ts_adapt_wnormtype", &set));
  if (set == PETSC_FALSE) {
    petsc_call(PetscOptionsSetValue(NULL, "-ts_adapt_wnormtype", "infinity"));
  }

  return FEENOX_OK;
}

// backward euler (it damps the acoustic waves) with iteration-based step
// control unless asked otherwise
int feenox_problem_setup_ts_thermal_hydraulics(TS ts) {
  if (thermal_hydraulics.hem) {
    // The steady solve satisfies M/U definitions only to its algebraic tolerance.
    // Do not turn those errors into artificial storage changes on the first step.
    PetscScalar *x = NULL;
    petsc_call(VecGetArray(feenox.pde.phi, &x));
    for (size_t j = 0; j < thermal_hydraulics.n_nodes; j++) {
      thermal_hydraulics.nodes[j].h_origin = x[TH_STATE(j)];
    }
    int error = thermal_hydraulics_conserved_from_state(x);
    petsc_call(VecRestoreArray(feenox.pde.phi, &x));
    feenox_call(error);
  }
  if (feenox.pde.ts_type == NULL) {
    petsc_call(TSSetType(ts, TSBEULER));
  }
  TSAdapt adapt;
  petsc_call(TSGetAdapt(ts, &adapt));
  if (feenox.pde.ts_adapt_type == NULL) {
    petsc_call(TSAdaptSetType(adapt, TSADAPTNONE));
    petsc_call(TSSetPostStep(ts, thermal_hydraulics_ts_post_step));
  }
  if (feenox_var_value(thermal_hydraulics.dt_factor) <= 1) {
    feenox_push_error_message("dt_factor has to be greater than one and not %g", feenox_var_value(thermal_hydraulics.dt_factor));
    return FEENOX_ERROR;
  }
  if (feenox_var_value(thermal_hydraulics.dt_grow_iterations) >= feenox_var_value(thermal_hydraulics.dt_shrink_iterations)) {
    feenox_push_error_message("dt_grow_iterations (%g) has to be less than dt_shrink_iterations (%g)", feenox_var_value(thermal_hydraulics.dt_grow_iterations), feenox_var_value(thermal_hydraulics.dt_shrink_iterations));
    return FEENOX_ERROR;
  }
  feenox_call(thermal_hydraulics_set_tolerances(ts));

  // retry failed steps with a smaller step (at most 10 times per step)
  petsc_call(TSAdaptSetScaleSolveFailed(adapt, 1.0/feenox_var_value(thermal_hydraulics.dt_factor)));
#if PETSC_VERSION_LT(3,22,0)
  // before 3.22 PETSC_UNLIMITED did not exist and -1 meant unlimited
  petsc_call(TSSetMaxSNESFailures(ts, -1));
#else
  petsc_call(TSSetMaxSNESFailures(ts, PETSC_UNLIMITED));
#endif
  return FEENOX_OK;
}
#endif

int feenox_problem_solve_post_thermal_hydraulics(void) {
  
#ifdef HAVE_PETSC
  
  const PetscScalar *x = NULL;
  petsc_call(VecGetArrayRead(feenox.pde.phi, &x));
  
  // heat exchanged and energy stored in the heat structures
  double total_heat = 0, total_energy = 0;
  for (th_heat_structure_t *hs = thermal_hydraulics.heat_structures; hs != NULL; hs = hs->hh.next) {
    double heat = 0, energy = 0;
    double side_heat[2] = {0,0};
    for (size_t k = 0; !hs->exchanger && k < thermal_hydraulics.n_pipes; k++) {
      th_pipe_t *pipe = &thermal_hydraulics.pipes[k];
      if (pipe->element->physical_group != hs->group) continue;
      heat += pipe->h_wall*pipe->P_h*pipe->L/2*
              (x[TH_SOLID(hs,pipe->a,hs->nr-1)]-x[TH_STATE(pipe->a)]+
               x[TH_SOLID(hs,pipe->b,hs->nr-1)]-x[TH_STATE(pipe->b)]);
    }
    for (size_t j = 0; j < thermal_hydraulics.n_nodes; j++) {
      if (hs->exchanger && hs->node_length[j] > 0) {
        for (int side = 0; side < 2; side++) {
          side_heat[side] += thermal_hydraulics_interface_heat(hs, j, side, x);
        }
      }
      for (size_t i = 0; i+1 < hs->nr; i++) {
        int l = hs->layer[i];
        for (int side = 0; side < 2; side++) {
          energy += hs->rho[l]*hs->cp[l]*hs->node_length[j]*
                    thermal_hydraulics_radial_weight(hs, i, side)*x[TH_SOLID(hs,j,i+side)];
        }
        if (hs->exchanger) {
          heat = side_heat[0]+side_heat[1];
          for (int side = 0; side < 2; side++) feenox_var_value(hs->side_heat[side]) = side_heat[side];
        }
      }
    }
    feenox_var_value(hs->heat) = heat;
    feenox_var_value(hs->energy) = energy;
    total_heat += heat;
    total_energy += energy;
  }
  if (thermal_hydraulics.heat_structures != NULL) {
    feenox_var_value(thermal_hydraulics.hs_heat) = total_heat;
    feenox_var_value(thermal_hydraulics.hs_energy) = total_energy;
  }
  
  int warned = 0;
  int error = FEENOX_OK;
  for (size_t j = 0; j < thermal_hydraulics.n_nodes; j++) {
    th_node_t *node = &thermal_hydraulics.nodes[j];
    th_hem_state_t evaluated;
    error = thermal_hydraulics_state(x, j, &evaluated);
    if (error != FEENOX_OK) break;
    th_state_t state = evaluated.state;
    double p = state.p;
    double T = state.T;
    
    // the velocity and mass flow at the nodes are the average of the adjacent pipes
    // (merged points average the pipes that geometrically end at them)
    double mdot = 0;
    double v = 0;
    size_t n = 0;
    for (size_t i = 0; i < thermal_hydraulics.n_pipes; i++) {
      size_t k = i;
      if (node->alias == j) {
        if (i >= node->n_pipes) break;
        k = node->pipe[i];
      } else if (thermal_hydraulics.pipes[k].element->node[0]->index_mesh != j &&
                 thermal_hydraulics.pipes[k].element->node[1]->index_mesh != j) {
        continue;
      }
      th_pipe_t *pipe = &thermal_hydraulics.pipes[k];
      double mdot_pipe = x[TH_MDOT(k)];
      mdot += mdot_pipe;
      v += mdot_pipe / (state.rho * pipe->A);
      n++;
    }
    if (n > 0) {
      mdot /= n;
      v /= n;
    }
    
    feenox_vector_set(thermal_hydraulics.rho_function->vector_value, j, state.rho);
    if (thermal_hydraulics.hem) {
      feenox_vector_set(thermal_hydraulics.T_function->vector_value, j, T);
      feenox_vector_set(thermal_hydraulics.quality_function->vector_value, j, evaluated.quality);
      feenox_vector_set(thermal_hydraulics.void_fraction_function->vector_value, j, evaluated.void_fraction);
    } else {
      feenox_vector_set(thermal_hydraulics.h_function->vector_value, j, state.h);
    }
    feenox_vector_set(thermal_hydraulics.v_function->vector_value, j, v);
    feenox_vector_set(thermal_hydraulics.mdot_function->vector_value, j, mdot);
    int first_rod = 1;
    for (th_heat_structure_t *hs = thermal_hydraulics.heat_structures; hs != NULL; hs = hs->hh.next) {
      size_t column = node->alias;
      if (hs->exchanger && hs->node_length[column] == 0 && hs->partner[column] < thermal_hydraulics.n_nodes) column = hs->partner[column];
      int active = hs->node_length[column] > 0;
      double center = active ? x[TH_SOLID(hs,column,0)] : NAN;
      double fuel_surface = active ? x[TH_SOLID(hs,column,hs->fuel_surface)] : NAN;
      double clad_surface = active ? x[TH_SOLID(hs,column,hs->nr-1)] : NAN;
      feenox_vector_set(hs->center_function->vector_value, j, center);
      feenox_vector_set(hs->fuel_surface_function->vector_value, j, fuel_surface);
      feenox_vector_set(hs->clad_surface_function->vector_value, j, clad_surface);
      if (!hs->exchanger && first_rod) {
        feenox_vector_set(thermal_hydraulics.fuel_center_function->vector_value, j, center);
        feenox_vector_set(thermal_hydraulics.fuel_surface_function->vector_value, j, fuel_surface);
        feenox_vector_set(thermal_hydraulics.clad_surface_function->vector_value, j, clad_surface);
        first_rod = 0;
      }
    }
    
    if (!thermal_hydraulics.hem && warned == 0) {
      if (T < thermal_hydraulics.fluid.T_min || T > thermal_hydraulics.fluid.T_max) {
        fprintf(stderr, "warning: temperature %g K at node %ld is out of the range of validity of %s\n", T, feenox.pde.mesh->node[j].tag, thermal_hydraulics.fluid.name);
        warned = 1;
      } else if (thermal_hydraulics.fluid.psat != NULL && p < thermal_hydraulics.fluid.psat(T)) {
        fprintf(stderr, "warning: pressure %g Pa at node %ld is below saturation for T = %g K (two-phase flow is not supported yet)\n", p, feenox.pde.mesh->node[j].tag, T);
        warned = 1;
      }
    }
  }
  
  petsc_call(VecRestoreArrayRead(feenox.pde.phi, &x));
  return error;
  
#endif
  return FEENOX_OK;
}

#ifdef HAVE_PETSC

static expr_t *thermal_hydraulics_material_expression(material_t *material, const char *name) {
  property_data_t *data = NULL;
  HASH_FIND_STR(material->property_datums, name, data);
  if (data == NULL) {
    feenox_push_error_message("material '%s' needs heat-structure property '%s'", material->name, name);
    return NULL;
  }
  return &data->expr;
}

static int thermal_hydraulics_init_solid_outputs(th_heat_structure_t *hs) {
  feenox_call(feenox_problem_fill_aux_solution(hs->center_function));
  feenox_call(feenox_problem_fill_aux_solution(hs->fuel_surface_function));
  feenox_call(feenox_problem_fill_aux_solution(hs->clad_surface_function));
  if (!hs->exchanger) {
    int first_rod = 1;
    for (th_heat_structure_t *other = thermal_hydraulics.heat_structures; other != hs; other = other->hh.next) {
      if (!other->exchanger) first_rod = 0;
    }
    if (first_rod) {
      feenox_call(feenox_problem_fill_aux_solution(thermal_hydraulics.fuel_center_function));
      feenox_call(feenox_problem_fill_aux_solution(thermal_hydraulics.fuel_surface_function));
      feenox_call(feenox_problem_fill_aux_solution(thermal_hydraulics.clad_surface_function));
    }
  }
  return FEENOX_OK;
}

// the coordinates of an exchanger station come from the pipe elements and
// not from the node, because MERGE replaces the node of a merged pipe end
// by the representative of its group, which can be located anywhere
static const double *thermal_hydraulics_station_point(th_heat_structure_t *hs, size_t j) {
  return (hs->station != NULL && !isnan(hs->station[3*j])) ? &hs->station[3*j] : feenox.pde.mesh->node[j].x;
}

static double thermal_hydraulics_axial_coordinate(th_heat_structure_t *hs, size_t j) {
  const double *xx = thermal_hydraulics_station_point(hs, j);
  double s = 0;
  for (int d = 0; d < 3; d++) s += hs->axis[d]*xx[d];
  return s;
}

static int thermal_hydraulics_init_exchanger(th_heat_structure_t *hs) {
  hs->group = feenox_get_physical_group_ptr(hs->primary_name, feenox.pde.mesh);
  hs->secondary = feenox_get_physical_group_ptr(hs->secondary_name, feenox.pde.mesh);
  if (hs->group == NULL || hs->secondary == NULL || hs->group == hs->secondary ||
      hs->group->dimension != 1 || hs->secondary->dimension != 1) {
    feenox_push_error_message("HEAT_STRUCTURE '%s' needs distinct PRIMARY and SECONDARY physical line groups", hs->group_name);
    return FEENOX_ERROR;
  }
  expr_t *geometry[] = {&hs->thickness_expr, &hs->cells_expr, hs->plate ? &hs->depth_expr : &hs->inner_radius_expr,
                        &hs->axis_expr[0], &hs->axis_expr[1], &hs->axis_expr[2]};
  double value[6];
  for (int i = 0; i < 6; i++) {
    if (feenox_expression_depends_on_space(geometry[i]) || feenox_depends_on_time(geometry[i]->variables)) {
      feenox_push_error_message("HEAT_STRUCTURE '%s' geometry must not depend on space or time", hs->group_name);
      return FEENOX_ERROR;
    }
    value[i] = feenox_expression_eval(geometry[i]);
    if (!isfinite(value[i]) || (i < 3 && value[i] <= 0)) {
      feenox_push_error_message("HEAT_STRUCTURE '%s' needs positive finite thickness, cells, depth or inner radius, and finite AXIS", hs->group_name);
      return FEENOX_ERROR;
    }
  }
  if (value[1] != floor(value[1]) || value[1] > 10000) {
    feenox_push_error_message("HEAT_STRUCTURE '%s' CELLS must be an integer in [1,10000]", hs->group_name);
    return FEENOX_ERROR;
  }
  double norm = gsl_hypot3(value[3], value[4], value[5]);
  if (!isfinite(norm) || norm <= 0) {
    feenox_push_error_message("HEAT_STRUCTURE '%s' needs a nonzero finite AXIS", hs->group_name);
    return FEENOX_ERROR;
  }
  for (int d = 0; d < 3; d++) hs->axis[d] = value[3+d]/norm;
  hs->depth = hs->plate ? value[2] : 0;
  hs->nr = (size_t)value[1]+1;
  hs->fuel_surface = (hs->nr-1)/2;
  feenox_check_alloc(hs->radius = calloc(hs->nr, sizeof(double)));
  feenox_check_alloc(hs->layer = calloc(hs->nr-1, sizeof(int)));
  feenox_check_alloc(hs->node_length = calloc(thermal_hydraulics.n_nodes, sizeof(double)));
  feenox_check_alloc(hs->partner = malloc(thermal_hydraulics.n_nodes*sizeof(size_t)));
  feenox_check_alloc(hs->station = malloc(3*thermal_hydraulics.n_nodes*sizeof(double)));
  for (size_t j = 0; j < 3*thermal_hydraulics.n_nodes; j++) hs->station[j] = NAN;
  for (size_t i = 0; i < hs->nr; i++) {
    hs->radius[i] = (hs->plate ? 0 : value[2])+value[0]*i/(hs->nr-1);
  }
  for (int side = 0; side < 2; side++) {
    if (feenox_expression_depends_on_space(&hs->h_expr[side])) {
      feenox_push_error_message("HEAT_STRUCTURE '%s' H_PRIMARY/H_SECONDARY must not depend on space", hs->group_name);
      return FEENOX_ERROR;
    }
    if (hs->has_perimeter[side]) {
      expr_t *expr = &hs->perimeter_expr[side];
      if (feenox_expression_depends_on_space(expr) || feenox_depends_on_time(expr->variables)) {
        feenox_push_error_message("HEAT_STRUCTURE '%s' interface perimeters must be constant in space and time", hs->group_name);
        return FEENOX_ERROR;
      }
      hs->perimeter[side] = feenox_expression_eval(expr);
    } else {
      hs->perimeter[side] = hs->plate ? hs->depth : 2*M_PI*hs->radius[side == 0 ? 0 : hs->nr-1];
    }
    if (!isfinite(hs->perimeter[side]) || hs->perimeter[side] <= 0) {
      feenox_push_error_message("HEAT_STRUCTURE '%s' needs positive finite interface perimeters", hs->group_name);
      return FEENOX_ERROR;
    }
  }
  material_t *material = feenox_get_material_ptr(hs->material_name[0]);
  if (material == NULL) {
    feenox_push_error_message("unknown HEAT_STRUCTURE material '%s'", hs->material_name[0]);
    return FEENOX_ERROR;
  }
  const char *properties[] = {"k", "rho_s", "cp"};
  for (int m = 0; m < 3; m++) {
    hs->properties[0][m] = thermal_hydraulics_material_expression(material, properties[m]);
    if (hs->properties[0][m] == NULL) return FEENOX_ERROR;
    if (hs->properties[0][m]->variables != NULL || hs->properties[0][m]->functions != NULL) {
      feenox_push_error_message("HEAT_STRUCTURE solid properties must be constant");
      return FEENOX_ERROR;
    }
  }
  size_t N = thermal_hydraulics.n_nodes;
  unsigned int *degree[2] = {NULL, NULL};
  for (int side = 0; side < 2; side++) {
    feenox_check_alloc(degree[side] = calloc(N, sizeof(unsigned int)));
  }
  for (size_t j = 0; j < N; j++) hs->partner[j] = N;
  double tolerance = 1e-8;
  for (size_t k = 0; k < thermal_hydraulics.n_pipes; k++) {
    th_pipe_t *pipe = &thermal_hydraulics.pipes[k];
    for (int side = 0; side < 2; side++) {
      if (pipe->element->physical_group != (side == 0 ? hs->group : hs->secondary)) continue;
      // use the element's own end coordinates, merged nodes may be elsewhere
      double projected = 0;
      for (int d = 0; d < 3; d++) projected += hs->axis[d]*pipe->dx[d];
      projected = fabs(projected);
      if (fabs(projected-pipe->L) > tolerance*pipe->L || projected <= 0) {
        feenox_push_error_message("HEAT_STRUCTURE '%s' pipes must be straight and parallel to AXIS", hs->group_name);
        return FEENOX_ERROR;
      }
      size_t ends[2] = {pipe->a, pipe->b};
      for (int m = 0; m < 2; m++) {
        double *station = &hs->station[3*ends[m]];
        const double *xx = pipe->element->node[m]->x;
        if (isnan(station[0])) {
          for (int d = 0; d < 3; d++) station[d] = xx[d];
        } else if (gsl_hypot3(station[0]-xx[0], station[1]-xx[1], station[2]-xx[2]) > tolerance*pipe->L) {
          feenox_push_error_message("HEAT_STRUCTURE '%s' has pipe ends at different locations merged into the same station", hs->group_name);
          return FEENOX_ERROR;
        }
      }
      degree[side][pipe->a]++;
      degree[side][pipe->b]++;
      if (side == 0) {
        hs->node_length[pipe->a] += pipe->L/2;
        hs->node_length[pipe->b] += pipe->L/2;
        hs->length += pipe->L;
      }
    }
  }
  if (hs->length <= 0) {
    feenox_push_error_message("HEAT_STRUCTURE '%s' PRIMARY has no pipe elements", hs->group_name);
    return FEENOX_ERROR;
  }
  tolerance *= hs->length;
  for (int side = 0; side < 2; side++) {
    int ends = 0;
    for (size_t j = 0; j < N; j++) {
      ends += degree[side][j] == 1;
      if (degree[side][j] > 2 || (degree[0][j] && degree[1][j])) {
        feenox_push_error_message("HEAT_STRUCTURE '%s' needs unbranched, hydraulically separate pipe groups", hs->group_name);
        return FEENOX_ERROR;
      }
    }
    if (ends != 2) {
      feenox_push_error_message("HEAT_STRUCTURE '%s' needs two nonempty unbranched pipe chains", hs->group_name);
      return FEENOX_ERROR;
    }
  }
  for (size_t j = 0; j < N; j++) {
    if (degree[0][j] == 0) continue;
    int matches = 0;
    for (size_t m = 0; m < N; m++) {
      if (degree[1][m] == 0) continue;
      if (fabs(thermal_hydraulics_axial_coordinate(hs,j)-thermal_hydraulics_axial_coordinate(hs,m)) <= tolerance) {
        if (hs->partner[m] != N) {
          feenox_push_error_message("HEAT_STRUCTURE '%s' has ambiguous axial stations", hs->group_name);
          return FEENOX_ERROR;
        }
        hs->partner[j] = m;
        hs->partner[m] = j;
        matches++;
      }
    }
    if (matches != 1) {
      feenox_push_error_message("HEAT_STRUCTURE '%s' requires matching unique axial stations", hs->group_name);
      return FEENOX_ERROR;
    }
  }
  for (size_t j = 0; j < N; j++) {
    if (degree[1][j] && hs->partner[j] == N) {
      feenox_push_error_message("HEAT_STRUCTURE '%s' requires matching axial meshes", hs->group_name);
      return FEENOX_ERROR;
    }
  }
  for (size_t k = 0; k < thermal_hydraulics.n_pipes; k++) {
    th_pipe_t *pipe = &thermal_hydraulics.pipes[k];
    if (pipe->element->physical_group != hs->group) continue;
    int matches = 0;
    for (size_t m = 0; m < thermal_hydraulics.n_pipes; m++) {
      th_pipe_t *other = &thermal_hydraulics.pipes[m];
      if (other->element->physical_group == hs->secondary &&
          ((other->a == hs->partner[pipe->a] && other->b == hs->partner[pipe->b]) ||
           (other->b == hs->partner[pipe->a] && other->a == hs->partner[pipe->b]))) matches++;
    }
    if (matches != 1) {
      feenox_push_error_message("HEAT_STRUCTURE '%s' requires matching axial elements", hs->group_name);
      return FEENOX_ERROR;
    }
  }
  feenox_free(degree[0]);
  feenox_free(degree[1]);
  feenox_call(thermal_hydraulics_init_solid_outputs(hs));
  return FEENOX_OK;
}

static int thermal_hydraulics_init_heat_structure(th_heat_structure_t *hs) {
  if (hs->exchanger) return thermal_hydraulics_init_exchanger(hs);
  HASH_FIND_STR(feenox.pde.mesh->physical_groups, hs->group_name, hs->group);
  if (hs->group == NULL || hs->group->dimension != 1 || hs->group->material == NULL) {
    feenox_push_error_message("HEAT_STRUCTURE needs a physical line group '%s' with a channel material", hs->group_name);
    return FEENOX_ERROR;
  }
  material_t *channel = hs->group->material;
  const char *geometry[] = {"fuel_radius", "gap_width", "clad_width", "fuel_cells", "gap_cells", "clad_cells"};
  double value[6];
  for (int i = 0; i < 6; i++) {
    property_data_t *data = NULL;
    HASH_FIND_STR(channel->property_datums, geometry[i], data);
    if (data == NULL && i != 0 && i != 3) {
      value[i] = i < 3 ? 0 : (value[i-3] > 0 ? 1 : 0);
      continue;
    }
    expr_t *expr = thermal_hydraulics_material_expression(channel, geometry[i]);
    if (expr == NULL) return FEENOX_ERROR;
    if (feenox_expression_depends_on_space(expr) || feenox_depends_on_time(expr->variables)) {
      feenox_push_error_message("heat-structure geometry '%s' must not depend on space or time", geometry[i]);
      return FEENOX_ERROR;
    }
    value[i] = feenox_expression_eval(expr);
    if (!isfinite(value[i]) || value[i] < 0 || ((i == 0 || i == 3) && value[i] == 0) ||
        (i >= 3 && (value[i] != floor(value[i]) || value[i] > 10000 || ((value[i-3] > 0) != (value[i] > 0))))) {
      feenox_push_error_message("heat-structure '%s' must be positive for active layers; absent layers need zero width and zero cells; cell counts must be integers <= 10000", geometry[i]);
      return FEENOX_ERROR;
    }
  }
  property_data_t *count = NULL;
  HASH_FIND_STR(channel->property_datums, "rod_count", count);
  hs->rod_count = 1;
  if (count != NULL) {
    if (feenox_expression_depends_on_space(&count->expr) || feenox_depends_on_time(count->expr.variables)) {
      feenox_push_error_message("rod_count must not depend on space or time");
      return FEENOX_ERROR;
    }
    hs->rod_count = feenox_expression_eval(&count->expr);
    if (!isfinite(hs->rod_count) || hs->rod_count <= 0) {
      feenox_push_error_message("rod_count must be positive and finite");
      return FEENOX_ERROR;
    }
  }
  hs->nr = 1+(size_t)value[3]+(size_t)value[4]+(size_t)value[5];
  hs->fuel_surface = (size_t)value[3];
  feenox_check_alloc(hs->radius = calloc(hs->nr, sizeof(double)));
  feenox_check_alloc(hs->layer = calloc(hs->nr-1, sizeof(int)));
  feenox_check_alloc(hs->node_length = calloc(thermal_hydraulics.n_nodes, sizeof(double)));
  size_t n = 0;
  double radius = 0;
  const char *properties[] = {"k", "rho_s", "cp"};
  for (int l = 0; l < 3; l++) {
    if (value[l+3] == 0) continue;
    material_t *material = feenox_get_material_ptr(hs->material_name[l]);
    if (material == NULL) {
      feenox_push_error_message("unknown heat-structure material '%s'", hs->material_name[l]);
      return FEENOX_ERROR;
    }
    for (int m = 0; m < 3; m++) {
      if ((hs->properties[l][m] = thermal_hydraulics_material_expression(material, properties[m])) == NULL) {
        return FEENOX_ERROR;
      }
      if (hs->properties[l][m]->variables != NULL || hs->properties[l][m]->functions != NULL) {
        feenox_push_error_message("heat-structure material '%s' property '%s' must be constant", material->name, properties[m]);
        return FEENOX_ERROR;
      }
    }
    size_t cells = (size_t)value[l+3];
    for (size_t i = 0; i < cells; i++) {
      hs->layer[n] = l;
      hs->radius[++n] = radius+value[l]*(i+1)/cells;
    }
    radius += value[l];
  }
  for (size_t k = 0; k < thermal_hydraulics.n_pipes; k++) {
    th_pipe_t *pipe = &thermal_hydraulics.pipes[k];
    if (pipe->element->physical_group == hs->group) {
      pipe->heat_structure = hs;
      hs->length += pipe->L;
      hs->node_length[pipe->a] += pipe->L/2;
      hs->node_length[pipe->b] += pipe->L/2;
    }
  }
  if (hs->length <= 0) {
    feenox_push_error_message("HEAT_STRUCTURE group '%s' has no pipe elements", hs->group_name);
    return FEENOX_ERROR;
  }
  if ((hs->power_expr = thermal_hydraulics_material_expression(channel, "hs_power")) == NULL) {
    return FEENOX_ERROR;
  }
  if (feenox_expression_depends_on_space(hs->power_expr)) {
    feenox_push_error_message("hs_power is total channel power and must not depend on space");
    return FEENOX_ERROR;
  }
  feenox_call(thermal_hydraulics_init_solid_outputs(hs));
  return FEENOX_OK;
}

static int thermal_hydraulics_update_heat_structure(th_heat_structure_t *hs) {
  hs->power = hs->exchanger ? 0 : feenox_expression_eval(hs->power_expr);
  if (!isfinite(hs->power) || hs->power < 0) {
    feenox_push_error_message("hs_power for heat structure '%s' must be finite and non-negative", hs->group_name);
    return FEENOX_ERROR;
  }
  for (int l = 0; l < (hs->exchanger ? 1 : 3); l++) {
    if (hs->properties[l][0] == NULL) continue;
    hs->k[l] = feenox_expression_eval(hs->properties[l][0]);
    hs->rho[l] = feenox_expression_eval(hs->properties[l][1]);
    hs->cp[l] = feenox_expression_eval(hs->properties[l][2]);
    if (!isfinite(hs->k[l]) || hs->k[l] <= 0 || !isfinite(hs->rho[l]) || hs->rho[l] <= 0 ||
        !isfinite(hs->cp[l]) || hs->cp[l] <= 0) {
      feenox_push_error_message("heat-structure material '%s' needs positive finite k, rho_s, and cp", hs->material_name[l]);
      return FEENOX_ERROR;
    }
    if (hs->exchanger) {
      for (int side = 0; side < 2; side++) {
        hs->coefficient[side] = feenox_expression_eval(&hs->h_expr[side]);
        if (!isfinite(hs->coefficient[side]) || hs->coefficient[side] <= 0) {
          feenox_push_error_message("HEAT_STRUCTURE '%s' needs positive finite H_PRIMARY/H_SECONDARY", hs->group_name);
          return FEENOX_ERROR;
        }
      }
    }
  }
  return FEENOX_OK;
}

// Axisymmetric linear-element lumped area: integral of 2*pi*r*N_side dr.
static double thermal_hydraulics_radial_weight(th_heat_structure_t *hs, size_t i, int side) {
  double a = hs->radius[i];
  double dr = hs->radius[i+1]-a;
  if (hs->exchanger && hs->plate) return hs->depth*dr/2;
  return (hs->exchanger ? 1 : hs->rod_count)*2*M_PI*dr*(a/2+dr*(side == 0 ? 1.0/6 : 1.0/3));
}

static double thermal_hydraulics_interface_heat(th_heat_structure_t *hs, size_t j, int side, const PetscScalar *x) {
  size_t fluid_node = side == 0 ? j : hs->partner[j];
  size_t surface = side == 0 ? 0 : hs->nr-1;
  return hs->coefficient[side]*hs->perimeter[side]*hs->node_length[j]*
         (x[TH_SOLID(hs,j,surface)]-x[TH_STATE(fluid_node)]);
}

static int thermal_hydraulics_set_initial_conditions(PetscScalar *x) {
  const char *names[] = {"p_0", "T_0", "mdot_0", "v_0", "T_solid_0", "h_0"};
  function_t *f[6];
  for (int i = 0; i < 6; i++) {
    f[i] = feenox_get_function_ptr(names[i]);
    int dim = feenox.pde.dim+(i == 4);
    if (f[i] != NULL && f[i]->n_arguments != dim) {
      feenox_push_error_message("initial condition '%s' needs %d arguments", names[i], dim);
      return FEENOX_ERROR;
    }
  }
  if (f[5] != NULL && (!thermal_hydraulics.hem || f[1] != NULL)) {
    feenox_push_error_message("h_0 requires HEM and cannot be combined with T_0");
    return FEENOX_ERROR;
  }
  if (f[2] != NULL && f[3] != NULL) {
    feenox_push_error_message("give either mdot_0 or v_0, not both");
    return FEENOX_ERROR;
  }
  if (f[4] != NULL && thermal_hydraulics.heat_structures == NULL) {
    feenox_push_error_message("T_solid_0 requires a HEAT_STRUCTURE");
    return FEENOX_ERROR;
  }
  for (size_t j = 0; j < thermal_hydraulics.n_nodes; j++) {
    double *xx = feenox.pde.mesh->node[j].x;
    if (f[0] != NULL) x[TH_P(j)] = feenox_function_eval(f[0], xx);
    if (thermal_hydraulics.hem) {
      if (f[1] != NULL) {
        th_state_t state;
        feenox_call(thermal_hydraulics_liquid_state(x[TH_P(j)], feenox_function_eval(f[1], xx), &state));
        x[TH_STATE(j)] = state.h;
      } else if (f[5] != NULL) {
        x[TH_STATE(j)] = feenox_function_eval(f[5], xx);
      }
      th_hem_state_t state;
      feenox_call(thermal_hydraulics_state(x, j, &state));
    } else {
      if (f[1] != NULL) x[TH_STATE(j)] = feenox_function_eval(f[1], xx);
      if (!isfinite(x[TH_P(j)]) || x[TH_P(j)] <= 0 || !isfinite(x[TH_STATE(j)]) ||
        x[TH_STATE(j)] < thermal_hydraulics.fluid.T_min || x[TH_STATE(j)] > thermal_hydraulics.fluid.T_max) {
        feenox_push_error_message("invalid initial fluid pressure or temperature at node %ld", feenox.pde.mesh->node[j].tag);
        return FEENOX_ERROR;
      }
    }
    for (th_heat_structure_t *hs = thermal_hydraulics.heat_structures; hs != NULL; hs = hs->hh.next) {
      const double *xs = thermal_hydraulics_station_point(hs, j);
      for (size_t i = 0; i < hs->nr; i++) {
        double args[4] = {hs->radius[i], xs[0], xs[1], xs[2]};
        x[TH_SOLID(hs,j,i)] = f[4] != NULL ? feenox_function_eval(f[4], args) : x[TH_STATE(j)];
        if (!isfinite(x[TH_SOLID(hs,j,i)]) || x[TH_SOLID(hs,j,i)] <= 0) {
              feenox_push_error_message("invalid initial solid temperature in '%s' at node %ld", hs->group_name, feenox.pde.mesh->node[j].tag);
          return FEENOX_ERROR;
        }
      }
    }
  }
  // merged points start with the state of their representative node
  for (size_t j = 0; j < thermal_hydraulics.n_nodes; j++) {
    size_t m = thermal_hydraulics.nodes[j].alias;
    if (m == j) continue;
    x[TH_P(j)] = x[TH_P(m)];
    x[TH_STATE(j)] = x[TH_STATE(m)];
  }
  for (size_t k = 0; k < thermal_hydraulics.n_pipes; k++) {
    th_pipe_t *pipe = &thermal_hydraulics.pipes[k];
    double xx[3];
    for (int d = 0; d < 3; d++) xx[d] = 0.5*(pipe->element->node[0]->x[d]+pipe->element->node[1]->x[d]);
    if (f[2] != NULL) x[TH_MDOT(k)] = feenox_function_eval(f[2], xx);
    if (f[3] != NULL) {
      double p = 0.5*(x[TH_P(pipe->a)]+x[TH_P(pipe->b)]);
      double T = 0.5*(x[TH_STATE(pipe->a)]+x[TH_STATE(pipe->b)]);
      th_state_t state;
      if (thermal_hydraulics.hem) {
        th_hem_state_t evaluated;
        feenox_call(thermal_hydraulics.fluid.state_ph(p, T, &evaluated));
        state = evaluated.state;
      } else {
        state = thermal_hydraulics.fluid.state_pT(p, T);
      }
      x[TH_MDOT(k)] = state.rho*pipe->A*feenox_function_eval(f[3], xx);
    }
    if (!isfinite(x[TH_MDOT(k)])) {
      feenox_push_error_message("invalid initial pipe flow at element %ld", pipe->element->tag);
      return FEENOX_ERROR;
    }
  }
  return FEENOX_OK;
}

static int thermal_hydraulics_property_defined(distribution_t *property, int group) {
  return property->defined && (property->full || (group >= 0 && property->defined_per_group[group]));
}

static expr_t *thermal_hydraulics_point_expression(material_t *material, th_point_t *point, const char *name) {
  if (point != NULL) {
    th_point_property_t *property = NULL;
    HASH_FIND_STR(point->properties, name, property);
    return property != NULL ? &property->expr : NULL;
  }
  property_data_t *data = NULL;
  HASH_FIND_STR(material->property_datums, name, data);
  return data != NULL ? &data->expr : NULL;
}

static int thermal_hydraulics_port_loss(physical_group_t *group, size_t j, const char *name, expr_t *expr) {
  if (strncmp(name, "K_", 2) != 0) return FEENOX_OK;
  double value = feenox_expression_eval(expr);
  if (!isfinite(value) || value < 0) {
    feenox_push_error_message("junction '%s' needs finite %s >= 0", group->name, name);
    return FEENOX_ERROR;
  }
  th_node_t *node = &thermal_hydraulics.nodes[j];
  int matched = 0;
  for (size_t i = 0; i < node->n_pipes; i++) {
    th_pipe_t *pipe = &thermal_hydraulics.pipes[node->pipe[i]];
    physical_group_t *pipe_group = pipe->element->physical_group;
    if (pipe_group != NULL && strcmp(name+2, pipe_group->name) == 0) {
      pipe->K[pipe->a == j ? 0 : 1] = value;
      matched = 1;
    }
  }
  if (!matched) {
    feenox_push_error_message("junction '%s' property '%s' does not match an attached pipe group", group->name, name);
    return FEENOX_ERROR;
  }
  return FEENOX_OK;
}

static int thermal_hydraulics_update_pump(th_point_t *pump, size_t j) {
  th_node_t *node = &thermal_hydraulics.nodes[j];
  if (node->n_pipes != 2) {
    feenox_push_error_message("PUMP '%s' needs exactly two incident pipe elements", pump->group_name);
    return FEENOX_ERROR;
  }
  double direction[3];
  for (int d = 0; d < 3; d++) {
    direction[d] = feenox_expression_eval(&pump->direction[d]);
  }
  double norm = gsl_hypot3(direction[0], direction[1], direction[2]);
  if (!isfinite(norm) || norm <= 0) {
    feenox_push_error_message("PUMP '%s' needs a finite nonzero DIRECTION", pump->group_name);
    return FEENOX_ERROR;
  }
  int suction_found = 0, discharge_found = 0;
  for (size_t i = 0; i < 2; i++) {
    th_pipe_t *pipe = &thermal_hydraulics.pipes[node->pipe[i]];
    double projection = 0;
    for (int d = 0; d < 3; d++) {
      projection += (pipe->a == j ? 1 : -1)*(pipe->dx[d]/pipe->L)*(direction[d]/norm);
    }
    if (projection < -1e-10) {
      pump->suction = node->pipe[i];
      suction_found++;
    } else if (projection > 1e-10) {
      pump->discharge = node->pipe[i];
      discharge_found++;
    }
  }
  if (suction_found != 1 || discharge_found != 1) {
    feenox_push_error_message("PUMP '%s' DIRECTION must have opposite nonzero projections on the two outward pipe tangents", pump->group_name);
    return FEENOX_ERROR;
  }
  double head = feenox_expression_eval(&pump->head);
  pump->A_ref = pump->has_area ? feenox_expression_eval(&pump->area) : 0;
  for (int side = 0; side < 2; side++) {
    pump->K_reverse[side] = feenox_expression_eval(&pump->reverse_loss[side]);
  }
  if (!isfinite(head) || head < 0 ||
      !isfinite(pump->K_reverse[0]) || pump->K_reverse[0] < 0 ||
      !isfinite(pump->K_reverse[1]) || pump->K_reverse[1] < 0 ||
      (pump->has_area && (!isfinite(pump->A_ref) || pump->A_ref <= 0))) {
    feenox_push_error_message("PUMP '%s' needs finite HEAD >= 0, K_REVERSE >= 0 and, if specified, A_REF > 0", pump->group_name);
    return FEENOX_ERROR;
  }
  pump->specific_work = 9.80665*head;
  node->pump = pump;
  return FEENOX_OK;
}

static int thermal_hydraulics_update_junctions(void) {
  mesh_t *mesh = feenox.pde.mesh;
  for (size_t j = 0; j < thermal_hydraulics.n_nodes; j++) {
    thermal_hydraulics.nodes[j].junction_group = NULL;
    thermal_hydraulics.nodes[j].pump = NULL;
  }
  for (size_t k = 0; k < thermal_hydraulics.n_pipes; k++) {
    for (int side = 0; side < 2; side++) {
      thermal_hydraulics.pipes[k].K[side] = 0;
      thermal_hydraulics.pipes[k].loss_area[side] = thermal_hydraulics.pipes[k].A;
    }
  }
  for (th_point_t *point = thermal_hydraulics.points; point != NULL; point = point->hh.next) {
    if (feenox_get_physical_group_ptr(point->group_name, mesh) == NULL) {
      feenox_push_error_message("undefined physical point group '%s' for %s", point->group_name, point->is_pump ? "PUMP" : "JUNCTION");
      return FEENOX_ERROR;
    }
  }
  for (physical_group_t *group = mesh->physical_groups; group != NULL; group = group->hh.next) {
    material_t *material = group->material;
    th_point_t *point = NULL;
    HASH_FIND_STR(thermal_hydraulics.points, group->name, point);
    if (material == NULL && point == NULL) continue;
    if (material != NULL && point != NULL) {
      feenox_push_error_message("point group '%s' has both a MATERIAL and a PUMP/JUNCTION declaration", group->name);
      return FEENOX_ERROR;
    }
    int configured = point != NULL;
    for (property_data_t *data = material != NULL ? material->property_datums : NULL; data != NULL; data = data->hh.next) {
      const char *name = data->property->name;
      configured |= strcmp(name, "K") == 0 || strcmp(name, "A_ref") == 0 || strncmp(name, "K_", 2) == 0;
    }
    if (!configured) continue;
    if (group->dimension != 0 || group->n_elements == 0) {
      feenox_push_error_message("point component needs a non-empty physical point group, not '%s'", group->name);
      return FEENOX_ERROR;
    }
    if (point != NULL && point->is_pump && group->n_elements != 1 && !point->merge) {
      feenox_push_error_message("PUMP '%s' needs exactly one physical point (or MERGE)", group->name);
      return FEENOX_ERROR;
    }
    for (size_t e = 0; e < group->n_elements; e++) {
      element_t *element = &mesh->element[group->element[e]];
      size_t j = thermal_hydraulics.nodes[element->node[0]->index_mesh].alias;
      th_node_t *node = &thermal_hydraulics.nodes[j];
      if (node->n_pipes < 2) {
        feenox_push_error_message("junction point '%s' at node %ld needs at least two attached pipes", group->name, mesh->node[j].tag);
        return FEENOX_ERROR;
      }
      if (node->junction_group != NULL) {
        if (node->junction_group == group) continue;
        feenox_push_error_message("node %ld has overlapping junction point groups '%s' and '%s'", mesh->node[j].tag, node->junction_group->name, group->name);
        return FEENOX_ERROR;
      }
      node->junction_group = group;
      for (int d = 0; d < 3; d++) {
        feenox_var_value(feenox.mesh.vars.arr_x[d]) = mesh->node[j].x[d];
      }
      if (point != NULL && point->is_pump) {
        feenox_call(thermal_hydraulics_update_pump(point, j));
      }
      expr_t *expr = thermal_hydraulics_point_expression(material, point, "K");
      double K = expr != NULL ? feenox_expression_eval(expr) : 0;
      expr = thermal_hydraulics_point_expression(material, point, "A_ref");
      int has_area = expr != NULL || (node->pump != NULL && node->pump->has_area);
      double A_ref = expr != NULL ? feenox_expression_eval(expr) : node->pump != NULL ? node->pump->A_ref : 0;
      if (!isfinite(K) || K < 0 || (has_area && (!isfinite(A_ref) || A_ref <= 0))) {
        feenox_push_error_message("junction '%s' needs finite K >= 0 and, if specified, finite A_ref > 0", group->name);
        return FEENOX_ERROR;
      }
      node->junction_area = thermal_hydraulics.pipes[node->pipe[0]].A;
      for (size_t i = 0; i < node->n_pipes; i++) {
        th_pipe_t *pipe = &thermal_hydraulics.pipes[node->pipe[i]];
        int side = pipe->a == j ? 0 : 1;
        pipe->K[side] = K;
        pipe->loss_area[side] = has_area ? A_ref : pipe->A;
        node->junction_area = GSL_MIN(node->junction_area, pipe->A);
      }
      if (has_area) node->junction_area = A_ref;
      if (point != NULL) {
        for (th_point_property_t *property = point->properties; property != NULL; property = property->hh.next) {
          feenox_call(thermal_hydraulics_port_loss(group, j, property->name, &property->expr));
        }
      } else {
        for (property_data_t *data = material->property_datums; data != NULL; data = data->hh.next) {
          feenox_call(thermal_hydraulics_port_loss(group, j, data->property->name, &data->expr));
        }
      }
    }
  }
  return FEENOX_OK;
}

// Low-Mach port pressure: common reference head, reversible area change,
// and a dissipative loss whose direction follows the actual flow.
// Unlike RELAP-7 Theory Manual rev. 3, section 9.6, this does not solve
// a compressible entropy-based junction Riemann problem.
static double thermal_hydraulics_port_pressure(th_pipe_t *pipe, int side, const PetscScalar *x) {
  size_t j = side == 0 ? pipe->a : pipe->b;
  th_node_t *node = &thermal_hydraulics.nodes[j];
  if (node->junction_group == NULL) return x[TH_P(j)];
  double throughflow = 0;
  double mdot = x[TH_MDOT(pipe-thermal_hydraulics.pipes)];
  for (size_t i = 0; i < node->n_pipes; i++) {
    throughflow += 0.5*fabs(x[TH_MDOT(node->pipe[i])]);
  }
  double rho = thermal_hydraulics.rho[j];
  double reference_head = gsl_pow_2(throughflow/node->junction_area)/(2*rho);
  double port_head = gsl_pow_2(mdot/pipe->A)/(2*rho);
  double K = pipe->K[side];
  double pump_head = 0;
  if (node->pump != NULL) {
    th_point_t *pump = node->pump;
    int suction = (size_t)(pipe-thermal_hydraulics.pipes) == pump->suction;
    th_pipe_t *in = &thermal_hydraulics.pipes[pump->suction];
    double pump_flow = (in->b == j ? 1 : -1)*x[TH_MDOT(pump->suction)];
    if (pump_flow < 0) K += pump->K_reverse[suction ? 0 : 1];
    pump_head = (suction ? -0.5 : 0.5)*rho*pump->specific_work;
  }
  double loss = K*mdot*fabs(mdot)/(2*rho*gsl_pow_2(pipe->loss_area[side]));
  return x[TH_P(j)]+reference_head-port_head+pump_head+(side == 0 ? -loss : loss);
}

static double thermal_hydraulics_junction_kinetic_energy(size_t j, const PetscScalar *x, double rho) {
  th_node_t *node = &thermal_hydraulics.nodes[j];
  if (node->junction_group == NULL) return 0;
  double energy = 0;
  for (size_t i = 0; i < node->n_pipes; i++) {
    size_t k = node->pipe[i];
    th_pipe_t *pipe = &thermal_hydraulics.pipes[k];
    energy += 0.5*pipe->L*pipe->A*gsl_pow_2(x[TH_MDOT(k)]/pipe->A)/(2*rho);
  }
  return energy;
}

// RELAP-7 Theory Manual, INL/EXT-14-31366 rev. 3, eqs. (739)-(750).
// https://www.osti.gov/servlets/purl/1498781
static double thermal_hydraulics_wall_coefficient(th_pipe_t *pipe, double p, double T, double mdot) {
  if (pipe->has_h_wall) {
    return pipe->h_wall;
  }
  th_fluid_t *fluid = &thermal_hydraulics.fluid;
  if (!isfinite(p) || p <= 0 || !isfinite(T) || T < fluid->T_min || T > fluid->T_max) {
    return NAN;
  }
  double rho = fluid->state_pT(p, T).rho;
  double mu = fluid->mu(rho, T);
  double k = fluid->k(p, T);
  double Pr = fluid->cp(p, T)*mu/k;
  double Re = GSL_MAX(1000, fabs(mdot)*pipe->D_h/(pipe->A*mu));
  double fw = 1/gsl_pow_2(1.58*log(Re)-3.28);
  double Nu = (fw/2)*(Re-1000)*Pr/(1+12.7*sqrt(fw/2)*(pow(Pr, 2.0/3)-1));
  double rho_wall = fluid->state_pT(p, pipe->T_wall).rho;
  double Pr_wall = fluid->cp(p, pipe->T_wall)*fluid->mu(rho_wall, pipe->T_wall)/fluid->k(p, pipe->T_wall);
  if (!isfinite(Pr) || Pr <= 0 || !isfinite(Pr_wall) || Pr_wall <= 0 || !isfinite(k) || k <= 0) {
    return NAN;
  }
  double ratio = GSL_MIN(20, GSL_MAX(0.05, Pr/Pr_wall));
  Nu *= pow(ratio, 0.11);

  double g = gsl_hypot3(feenox_var_value(thermal_hydraulics.g[0]),
                       feenox_var_value(thermal_hydraulics.g[1]),
                       feenox_var_value(thermal_hydraulics.g[2]));
  double rho_film = fluid->state_pT(p, 0.5*(T+pipe->T_wall)).rho;
  double Gr = g*fabs(fluid->beta(p, T)*(pipe->T_wall-T))*gsl_pow_3(pipe->D_h)*gsl_pow_2(rho_film/mu);
  double Ra = Gr*Pr;
  double Nu_nc = GSL_MAX(0.59*pow(Ra, 0.25), 0.13*cbrt(Ra));
  return GSL_MAX(4.36, GSL_MAX(Nu, Nu_nc))*k/pipe->D_h;
}

// evaluate the pipe properties and the boundary conditions at the nodes
static int thermal_hydraulics_update_properties(void) {
  
  for (size_t k = 0; k < thermal_hydraulics.n_pipes; k++) {
    th_pipe_t *pipe = &thermal_hydraulics.pipes[k];
    element_t *e = pipe->element;
    material_t *material = feenox_fem_get_material(e);
    int group = -1;
    int i = 0;
    physical_group_t *physical_group = NULL;
    for (physical_group = feenox.pde.mesh->physical_groups; physical_group != NULL; physical_group = physical_group->hh.next) {
      if (physical_group == e->physical_group) {
        group = i;
        break;
      }
      i++;
    }
    
    double x[3] = {
      0.5*(e->node[0]->x[0] + e->node[1]->x[0]),
      0.5*(e->node[0]->x[1] + e->node[1]->x[1]),
      0.5*(e->node[0]->x[2] + e->node[1]->x[2])
    };

    // diameter
    double D = (thermal_hydraulics.D.defined) ? thermal_hydraulics.D.eval(&thermal_hydraulics.D, x, material) : 0;
    // area
    pipe->A = (thermal_hydraulics.A.defined) ? thermal_hydraulics.A.eval(&thermal_hydraulics.A, x, material) : 0;
    if (pipe->A <= 0 && D > 0) {
      pipe->A = M_PI*D*D/4.0;
    }
    if (pipe->A <= 0) {
      feenox_push_error_message("element %ld has a non-positive flow area (give either 'A' or 'D')", e->tag);
      return FEENOX_ERROR;
    }
    
    // hydraulic diameter
    pipe->D_h = (thermal_hydraulics.D_h.defined) ? thermal_hydraulics.D_h.eval(&thermal_hydraulics.D_h, x, material) : 0;
    if (pipe->D_h <= 0) {
      pipe->D_h = (D > 0) ? D : sqrt(4*pipe->A/M_PI);
    }
    
    pipe->roughness = (thermal_hydraulics.roughness.defined) ? thermal_hydraulics.roughness.eval(&thermal_hydraulics.roughness, x, material) : 0;
    pipe->f = (thermal_hydraulics.f.defined) ? thermal_hydraulics.f.eval(&thermal_hydraulics.f, x, material) : 0;
    pipe->f_given = (pipe->f > 0);
    pipe->q = (thermal_hydraulics.q.defined) ? thermal_hydraulics.q.eval(&thermal_hydraulics.q, x, material) : 0;
    pipe->P_h = thermal_hydraulics_property_defined(&thermal_hydraulics.P_h, group) ?
                thermal_hydraulics.P_h.eval(&thermal_hydraulics.P_h, x, material) : 4*pipe->A/pipe->D_h;
    th_heat_structure_t *hs = pipe->heat_structure;
    if (hs != NULL && !thermal_hydraulics_property_defined(&thermal_hydraulics.P_h, group)) {
      pipe->P_h = hs->rod_count*2*M_PI*hs->radius[hs->nr-1];
    }
    pipe->has_T_wall = thermal_hydraulics_property_defined(&thermal_hydraulics.T_wall, group);
    pipe->has_q_wall = thermal_hydraulics_property_defined(&thermal_hydraulics.q_wall, group);
    pipe->has_h_wall = thermal_hydraulics_property_defined(&thermal_hydraulics.h_wall, group);
    if (thermal_hydraulics.hem && (!isfinite(pipe->f) || !pipe->f_given ||
        !isfinite(pipe->q) || pipe->has_T_wall || pipe->has_h_wall)) {
      feenox_push_error_message("HEM requires a finite positive explicit Darcy factor f, finite q and no T_wall or h_wall");
      return FEENOX_ERROR;
    }
    
    // TODO: can we check for this at parse time?
    if (pipe->has_T_wall && pipe->has_q_wall) {
      feenox_push_error_message("element %ld has both 'T_wall' and 'q_wall'; specify only one wall heating model", e->tag);
      return FEENOX_ERROR;
    }
    if (hs != NULL && (pipe->has_T_wall || pipe->has_q_wall)) {
      feenox_push_error_message("HEAT_STRUCTURE pipe cannot also have T_wall or q_wall");
      return FEENOX_ERROR;
    }
    if (pipe->has_h_wall && !pipe->has_T_wall && hs == NULL) {
      feenox_push_error_message("element %ld has 'h_wall' without 'T_wall'", e->tag);
      return FEENOX_ERROR;
    }
    pipe->T_wall = pipe->has_T_wall ? thermal_hydraulics.T_wall.eval(&thermal_hydraulics.T_wall, x, material) : 0;
    pipe->q_wall = pipe->has_q_wall ? thermal_hydraulics.q_wall.eval(&thermal_hydraulics.q_wall, x, material) : 0;
    pipe->h_wall = pipe->has_h_wall ? thermal_hydraulics.h_wall.eval(&thermal_hydraulics.h_wall, x, material) : 0;
    if (hs != NULL && (!pipe->has_h_wall || pipe->h_wall <= 0 || pipe->P_h <= 0)) {
      feenox_push_error_message("HEAT_STRUCTURE pipe needs positive h_wall and P_h");
      return FEENOX_ERROR;
    }
    if (!isfinite(pipe->P_h) || pipe->P_h < 0 ||
        !isfinite(pipe->q_wall) || !isfinite(pipe->h_wall) || pipe->h_wall < 0) {
      feenox_push_error_message("element %ld needs finite wall properties with P_h >= 0 and h_wall >= 0", e->tag);
      return FEENOX_ERROR;
    }
    if (pipe->has_T_wall && (!isfinite(pipe->T_wall) ||
        pipe->T_wall < thermal_hydraulics.fluid.T_min || pipe->T_wall > thermal_hydraulics.fluid.T_max)) {
      feenox_push_error_message("element %ld has T_wall outside the liquid-water range [%g, %g] K",
                                e->tag, thermal_hydraulics.fluid.T_min, thermal_hydraulics.fluid.T_max);
      return FEENOX_ERROR;
    }
  }
  
  feenox_call(thermal_hydraulics_update_junctions());

  // node volumes, heat and reference areas
  for (size_t j = 0; j < thermal_hydraulics.n_nodes; j++) {
    th_node_t *node = &thermal_hydraulics.nodes[j];
    node->V = 0;
    node->Q = 0;
    for (size_t i = 0; i < node->n_pipes; i++) {
      th_pipe_t *pipe = &thermal_hydraulics.pipes[node->pipe[i]];
      node->V += 0.5 * pipe->A * pipe->L;
      node->Q += 0.5 * pipe->q * pipe->A * pipe->L;
    }
    node->A = (node->n_pipes > 0) ? thermal_hydraulics.pipes[node->pipe[0]].A : 0;
    
    node->has_p = node->has_T = node->has_rho = node->has_h = node->has_v = node->has_mdot = 0;
    node->has_p0 = node->has_T0 = 0;
  }
  
  // boundary conditions
  mesh_t *mesh = feenox.pde.mesh;
  for (physical_group_t *physical_group = mesh->physical_groups; physical_group != NULL; physical_group = physical_group->hh.next) {
    for (size_t l = 0; l < physical_group->n_bcs; l++) {
      bc_data_t *bc_data = NULL;
      DL_FOREACH(physical_group->bc[l]->bc_datums, bc_data) {
        for (size_t i = 0; i < physical_group->n_elements; i++) {
          element_t *e = &mesh->element[physical_group->element[i]];
          for (unsigned int m = 0; m < e->type->nodes; m++) {
            size_t j = e->node[m]->index_mesh;
            th_node_t *node = &thermal_hydraulics.nodes[j];
            feenox_var_value(feenox.mesh.vars.x) = e->node[m]->x[0];
            feenox_var_value(feenox.mesh.vars.y) = e->node[m]->x[1];
            feenox_var_value(feenox.mesh.vars.z) = e->node[m]->x[2];
            
            if (bc_data->condition.items != NULL && fabs(feenox_expression_eval(&bc_data->condition)) < DEFAULT_CONDITION_THRESHOLD) {
              continue;
            }
            
            double value = feenox_expression_eval(&bc_data->expr);
            switch (bc_data->type_phys) {
              case BC_TYPE_TH_PRESSURE:
                node->has_p = 1;
                node->p_bc = value;
              break;
              case BC_TYPE_TH_STAGNATION_PRESSURE:
                node->has_p0 = 1;
                node->p0_bc = value;
              break;
              case BC_TYPE_TH_STAGNATION_TEMPERATURE:
                node->has_T0 = 1;
                node->T0_bc = value;
              break;
              case BC_TYPE_TH_TEMPERATURE:
                node->has_T = 1;
                node->T_bc = value;
              break;
              case BC_TYPE_TH_DENSITY:
                node->has_rho = 1;
                node->rho_bc = value;
              break;
              case BC_TYPE_TH_ENTHALPY:
                node->has_h = 1;
                node->h_bc = value;
              break;
              case BC_TYPE_TH_VELOCITY:
                node->has_v = 1;
                node->v_bc = value;
              break;
              case BC_TYPE_TH_MASS_FLOW:
                node->has_mdot = 1;
                node->mdot_bc = value;
              break;
            }
          }
        }
      }
    }
  }
  
  // consistency checks and reference values
  int n_p = 0;
  int n_T = 0;
  thermal_hydraulics.mdot_ref = 0;
  for (size_t j = 0; j < thermal_hydraulics.n_nodes; j++) {
    th_node_t *node = &thermal_hydraulics.nodes[j];
    if (node->alias != j &&(node->has_p || node->has_T || node->has_rho || node->has_h || node->has_v || node->has_mdot || node->has_p0 || node->has_T0)) {
      feenox_push_error_message("node %ld belongs to a MERGE point group and cannot have boundary conditions", mesh->node[j].tag);
      return FEENOX_ERROR;
    }
    if (node->has_p0 != node->has_T0) {
      feenox_push_error_message("node %ld requires both 'p0' and 'T0' boundary conditions", mesh->node[j].tag);
      return FEENOX_ERROR;
    }
    if (node->has_p0) {
      if (node->n_pipes != 1) {
        feenox_push_error_message("node %ld: 'p0' and 'T0' boundary conditions require a pipe endpoint", mesh->node[j].tag);
        return FEENOX_ERROR;
      }
      if (node->has_p || node->has_T || node->has_rho || node->has_h || node->has_v || node->has_mdot) {
        feenox_push_error_message("node %ld: 'p0' and 'T0' conflict with p, T, rho, h, v, or mdot boundary conditions", mesh->node[j].tag);
        return FEENOX_ERROR;
      }
      if (!isfinite(node->p0_bc) || node->p0_bc <= 0) {
        feenox_push_error_message("node %ld needs finite stagnation pressure 'p0' > 0", mesh->node[j].tag);
        return FEENOX_ERROR;
      }
      if (!isfinite(node->T0_bc) || node->T0_bc < thermal_hydraulics.fluid.T_min ||
          node->T0_bc > thermal_hydraulics.fluid.T_max) {
        feenox_push_error_message("node %ld has T0 outside the liquid-water range [%g, %g] K",
                                  mesh->node[j].tag, thermal_hydraulics.fluid.T_min, thermal_hydraulics.fluid.T_max);
        return FEENOX_ERROR;
      }
      th_state_t state = thermal_hydraulics.fluid.state_pT(node->p0_bc, node->T0_bc);
      if (!isfinite(state.rho) || state.rho <= 0 || !isfinite(state.h)) {
        feenox_push_error_message("node %ld has an invalid reservoir state at (p0, T0)", mesh->node[j].tag);
        return FEENOX_ERROR;
      }
    }
    if (node->has_v && node->has_mdot) {
      feenox_push_error_message("node %ld has both 'v' and 'mdot' boundary conditions", mesh->node[j].tag);
      return FEENOX_ERROR;
    }
    if (node->has_p && (node->has_v || node->has_mdot)) {
      feenox_push_error_message("node %ld has both a pressure and a flow boundary condition", mesh->node[j].tag);
      return FEENOX_ERROR;
    }
    if (node->has_T && node->has_rho) {
      feenox_push_error_message("node %ld has both 'T' and 'rho' boundary conditions", mesh->node[j].tag);
      return FEENOX_ERROR;
    }
    if (node->has_h && (node->has_T || node->has_rho || node->has_p0 || node->has_T0)) {
      feenox_push_error_message("node %ld: 'h' conflicts with T, rho, p0 or T0 boundary conditions", mesh->node[j].tag);
      return FEENOX_ERROR;
    }
    if (node->junction_group != NULL && (node->has_p || node->has_v || node->has_mdot)) {
      feenox_push_error_message("junction point '%s' cannot also have p, v, or mdot boundary conditions", node->junction_group->name);
      return FEENOX_ERROR;
    }
    
    n_p += node->has_p || node->has_p0;
    n_T += node->has_T || node->has_rho || node->has_T0 || node->has_h;
    
    if (node->has_mdot) {
      thermal_hydraulics.mdot_ref = GSL_MAX(thermal_hydraulics.mdot_ref, fabs(node->mdot_bc));
    } else if (node->has_v) {
      double rho = (node->has_rho) ? node->rho_bc : 1000.0;
      thermal_hydraulics.mdot_ref = GSL_MAX(thermal_hydraulics.mdot_ref, fabs(rho * node->v_bc * node->A));
    }
  }
  
  // a transient starting from initial fields does not need a steady state (e.g. a closed loop)
  if (thermal_hydraulics.transient == 0 && n_p == 0 && !thermal_hydraulics_has_initial_fields()) {
    feenox_push_error_message("steady-state thermal_hydraulics problems need at least one pressure boundary condition 'p' or 'p0'");
    return FEENOX_ERROR;
  }
  if (n_T == 0 && !(feenox_special_var_value(end_time) > 0 &&
      (feenox_get_function_ptr("T_0") != NULL || (thermal_hydraulics.hem && feenox_get_function_ptr("h_0") != NULL)))) {
    feenox_push_error_message("thermal_hydraulics problems need at least one boundary condition with temperature 'T', density 'rho', stagnation temperature 'T0' or HEM enthalpy 'h'");
    return FEENOX_ERROR;
  }
  
  if (thermal_hydraulics.mdot_ref == 0) {
    thermal_hydraulics.mdot_ref = 1.0;
  }
  thermal_hydraulics.p_ref = 1e3;
  thermal_hydraulics.h_ref = 1e3;
  
  return FEENOX_OK;
}

static int thermal_hydraulics_branch_flow_guess(PetscScalar *x) {
  int branching = 0;
  for (size_t j = 0; j < thermal_hydraulics.n_nodes; j++) {
    branching |= thermal_hydraulics.nodes[j].n_pipes > 2;
  }
  if (!branching) return FEENOX_OK;

  struct flow_seed {
    size_t parent;
    size_t pipe;
    double inflow;
  } *seed = NULL;
  size_t *queue = NULL;
  feenox_check_alloc(seed = calloc(thermal_hydraulics.n_nodes, sizeof(*seed)));
  feenox_check_alloc(queue = calloc(thermal_hydraulics.n_nodes, sizeof(*queue)));
  int error = FEENOX_OK;
  size_t n_pressure = 0;
  double p_min = INFINITY, p_max = -INFINITY;
  for (size_t j = 0; j < thermal_hydraulics.n_nodes; j++) {
    seed[j].parent = SIZE_MAX;
    th_node_t *node = &thermal_hydraulics.nodes[j];
    if (node->has_p) {
      n_pressure++;
      p_min = GSL_MIN(p_min, node->p_bc);
      p_max = GSL_MAX(p_max, node->p_bc);
    }
    if (node->has_mdot) {
      seed[j].inflow = node->mdot_bc;
    } else if (node->has_v) {
      double rho = node->rho_bc;
      if (!node->has_rho) {
        th_hem_state_t state;
        double h = node->has_h ? node->h_bc : x[TH_STATE(j)];
        if (node->has_T) h = thermal_hydraulics.fluid.state_pT(x[TH_P(j)], node->T_bc).h;
        error = thermal_hydraulics.fluid.state_ph(x[TH_P(j)], h, &state);
        if (error != FEENOX_OK) goto cleanup;
        rho = state.state.rho;
      }
      seed[j].inflow = rho*node->v_bc*node->A;
    }
  }
  if (n_pressure > 1 && p_max > p_min) {
    Mat matrix = NULL;
    Vec rhs = NULL, pressure = NULL;
    KSP ksp = NULL;
    PC pc = NULL;
    double *conductance = NULL;
    feenox_check_alloc(conductance = calloc(thermal_hydraulics.n_pipes, sizeof(*conductance)));
    for (size_t k = 0; k < thermal_hydraulics.n_pipes; k++) {
      th_pipe_t *pipe = &thermal_hydraulics.pipes[k];
      th_hem_state_t a, b;
      error = thermal_hydraulics_state(x, pipe->a, &a);
      if (error == FEENOX_OK) error = thermal_hydraulics_state(x, pipe->b, &b);
      if (error != FEENOX_OK) {
        free(conductance);
        goto cleanup;
      }
      double rho = 0.5*(a.state.rho+b.state.rho);
      double resistance = pipe->f*pipe->L/pipe->D_h/(2*rho*pipe->A*pipe->A);
      conductance[k] = 1/sqrt(resistance*(p_max-p_min));
    }
    // A linear resistive network supplies a mass-balanced nonzero seed on
    // every driven path, including the non-tree edges of split/rejoin loops.
    PetscInt N = thermal_hydraulics.n_nodes;
    petsc_call(MatCreateSeqAIJ(PETSC_COMM_SELF, N, N, 0, NULL, &matrix));
    petsc_call(MatSetOption(matrix, MAT_NEW_NONZERO_ALLOCATION_ERR, PETSC_FALSE));
    petsc_call(VecCreateSeq(PETSC_COMM_SELF, N, &rhs));
    petsc_call(VecDuplicate(rhs, &pressure));
    for (size_t j = 0; j < thermal_hydraulics.n_nodes; j++) {
      th_node_t *node = &thermal_hydraulics.nodes[j];
      double diagonal = 0;
      if (node->has_p) {
        diagonal = 1;
      } else {
        for (size_t i = 0; i < node->n_pipes; i++) {
          size_t k = node->pipe[i];
          th_pipe_t *pipe = &thermal_hydraulics.pipes[k];
          size_t other = pipe->a == j ? pipe->b : pipe->a;
          diagonal += conductance[k];
          petsc_call(MatSetValue(matrix, j, other, -conductance[k], INSERT_VALUES));
        }
      }
      petsc_call(MatSetValue(matrix, j, j, diagonal, INSERT_VALUES));
      petsc_call(VecSetValue(rhs, j, node->has_p ? node->p_bc-p_min : seed[j].inflow, INSERT_VALUES));
    }
    petsc_call(MatAssemblyBegin(matrix, MAT_FINAL_ASSEMBLY));
    petsc_call(MatAssemblyEnd(matrix, MAT_FINAL_ASSEMBLY));
    petsc_call(VecAssemblyBegin(rhs));
    petsc_call(VecAssemblyEnd(rhs));
    petsc_call(KSPCreate(PETSC_COMM_SELF, &ksp));
    petsc_call(KSPSetOperators(ksp, matrix, matrix));
    petsc_call(KSPSetType(ksp, KSPPREONLY));
    petsc_call(KSPGetPC(ksp, &pc));
    petsc_call(PCSetType(pc, PCLU));
    petsc_call(KSPSolve(ksp, rhs, pressure));
    KSPConvergedReason reason;
    petsc_call(KSPGetConvergedReason(ksp, &reason));
    if (reason < 0) {
      feenox_push_error_message("HEM pressure-network initial guess failed with KSP reason %d", (int)reason);
      error = FEENOX_ERROR;
    } else {
      const PetscScalar *p = NULL;
      petsc_call(VecGetArrayRead(pressure, &p));
      if (feenox_get_function_ptr("p_guess") == NULL) {
        for (size_t j = 0; j < thermal_hydraulics.n_nodes; j++) x[TH_P(j)] = p_min+p[j];
      }
      for (size_t k = 0; k < thermal_hydraulics.n_pipes; k++) {
        th_pipe_t *pipe = &thermal_hydraulics.pipes[k];
        x[TH_MDOT(k)] = conductance[k]*(p[pipe->a]-p[pipe->b]);
      }
      petsc_call(VecRestoreArrayRead(pressure, &p));
    }
    petsc_call(KSPDestroy(&ksp));
    petsc_call(VecDestroy(&pressure));
    petsc_call(VecDestroy(&rhs));
    petsc_call(MatDestroy(&matrix));
    free(conductance);
    goto cleanup;
  }
  for (size_t k = 0; k < thermal_hydraulics.n_pipes; k++) x[TH_MDOT(k)] = 0;
  for (size_t root = 0; root < thermal_hydraulics.n_nodes; root++) {
    if (!thermal_hydraulics.nodes[root].has_p || seed[root].parent != SIZE_MAX) continue;
    size_t count = 1;
    queue[0] = root;
    seed[root].parent = root;
    for (size_t head = 0; head < count; head++) {
      size_t j = queue[head];
      th_node_t *node = &thermal_hydraulics.nodes[j];
      for (size_t i = 0; i < node->n_pipes; i++) {
        size_t k = node->pipe[i];
        th_pipe_t *pipe = &thermal_hydraulics.pipes[k];
        size_t other = pipe->a == j ? pipe->b : pipe->a;
        if (seed[other].parent != SIZE_MAX) continue;
        seed[other].parent = j;
        seed[other].pipe = k;
        queue[count++] = other;
      }
    }
    // Accumulate prescribed boundary inflows toward a pressure endpoint,
    // which supplies the balance. Non-tree edges start at zero.
    for (size_t head = count; head > 1; head--) {
      size_t j = queue[head-1];
      size_t k = seed[j].pipe;
      x[TH_MDOT(k)] = (thermal_hydraulics.pipes[k].a == j ? 1 : -1)*seed[j].inflow;
      seed[seed[j].parent].inflow += seed[j].inflow;
    }
  }
cleanup:
  free(queue);
  free(seed);
  return error;
}

static int thermal_hydraulics_initial_guess(PetscScalar *x) {
  
  // average pressure and temperature from the BCs
  double p_guess = 0;
  double T_guess = 0;
  int n_p = 0;
  int n_T = 0;
  for (size_t j = 0; j < thermal_hydraulics.n_nodes; j++) {
    th_node_t *node = &thermal_hydraulics.nodes[j];
    if (node->has_p) {
      p_guess += node->p_bc;
      n_p++;
    } else if (node->has_p0) {
      p_guess += node->p0_bc;
      n_p++;
    }
    if (node->has_T) {
      T_guess += node->T_bc;
      n_T++;
    } else if (node->has_T0) {
      T_guess += node->T0_bc;
      n_T++;
    }
  }
  p_guess = (n_p > 0) ? p_guess/n_p : 1e5;
  
  if (n_T == 0) {
    for (size_t j = 0; j < thermal_hydraulics.n_nodes; j++) {
      th_node_t *node = &thermal_hydraulics.nodes[j];
      if (node->has_rho) {
        T_guess += thermal_hydraulics.fluid.T_from_p_rho(p_guess, node->rho_bc);
        n_T++;
      }
    }
  }
  T_guess = (n_T > 0) ? T_guess/n_T : 300;
  double h_guess = 0;
  int n_h = 0;
  for (size_t j = 0; j < thermal_hydraulics.n_nodes; j++) {
    th_node_t *node = &thermal_hydraulics.nodes[j];
    if (node->has_h) {
      th_hem_state_t boundary;
      feenox_call(thermal_hydraulics.fluid.state_ph(p_guess, node->h_bc, &boundary));
      h_guess += node->h_bc;
      n_h++;
    }
  }
  if (n_h > 0) h_guess /= n_h;
  
  // total mass flow entering through flow BCs
  double mdot_guess = 0;
  int mdot_sign = 1;
  double mdot_out_guess = 0;
  int mdot_out_sign = 1;
  double rho_guess = thermal_hydraulics.fluid.state_pT(p_guess, T_guess).rho;
  if (n_h > 0) {
    th_hem_state_t state;
    feenox_call(thermal_hydraulics.fluid.state_ph(p_guess, h_guess, &state));
    rho_guess = state.state.rho;
  }
  for (size_t j = 0; j < thermal_hydraulics.n_nodes; j++) {
    th_node_t *node = &thermal_hydraulics.nodes[j];
    double rho_in = node->has_rho ? node->rho_bc : rho_guess;
    if (node->has_h && node->has_v) {
      th_hem_state_t boundary;
      feenox_call(thermal_hydraulics.fluid.state_ph(p_guess, node->h_bc, &boundary));
      rho_in = boundary.state.rho;
    }
    double inflow = node->has_mdot ? node->mdot_bc :
                    node->has_v ? rho_in*node->v_bc*node->A : 0;
    if (inflow > 0) {
      if (mdot_guess == 0 && node->n_pipes == 1) {
        mdot_sign = -node->sign[0];
      }
      mdot_guess += inflow;
    } else if (thermal_hydraulics.hem && inflow < 0) {
      if (mdot_out_guess == 0 && node->n_pipes == 1) {
        mdot_out_sign = node->sign[0];
      }
      mdot_out_guess -= inflow;
    }
  }
  if (mdot_guess == 0 && mdot_out_guess > 0) {
    mdot_guess = mdot_out_guess;
    mdot_sign = mdot_out_sign;
  }
  
  // optional user-provided initial guesses
///pr_thermal_hydraulics+p_guess+description Initial guess for the pressure as a function of space (optional).
  function_t *p_guess_function = feenox_get_function_ptr("p_guess");
///pr_thermal_hydraulics+T_guess+description Initial guess for the temperature as a function of space (optional).
  function_t *T_guess_function = feenox_get_function_ptr("T_guess");
///pr_thermal_hydraulics+h_guess+description HEM initial specific enthalpy (J/kg) as a function of space. Mutually exclusive with `T_guess`. If neither is given, HEM uses the mean prescribed boundary enthalpy when available, otherwise the temperature-based guess.
  function_t *h_guess_function = feenox_get_function_ptr("h_guess");
  if (h_guess_function != NULL && (!thermal_hydraulics.hem || T_guess_function != NULL)) {
    feenox_push_error_message("h_guess requires HEM and cannot be combined with T_guess");
    return FEENOX_ERROR;
  }
  
  for (size_t j = 0; j < thermal_hydraulics.n_nodes; j++) {
    double *xx = feenox.pde.mesh->node[j].x;
    x[TH_P(j)] = (p_guess_function != NULL) ? feenox_function_eval(p_guess_function, xx) : p_guess;
    double T = (T_guess_function != NULL) ? feenox_function_eval(T_guess_function, xx) : T_guess;
    x[TH_STATE(j)] = T;
    if (thermal_hydraulics.hem) {
      th_state_t state;
      if (h_guess_function != NULL || (n_h > 0 && T_guess_function == NULL)) {
        th_hem_state_t evaluated;
        double h = h_guess_function != NULL ? feenox_function_eval(h_guess_function, xx) : h_guess;
        feenox_call(thermal_hydraulics.fluid.state_ph(x[TH_P(j)], h, &evaluated));
        state = evaluated.state;
      } else {
        feenox_call(thermal_hydraulics_liquid_state(x[TH_P(j)], T, &state));
      }
      x[TH_STATE(j)] = state.h;
      th_node_t *node = &thermal_hydraulics.nodes[j];
      if (node->has_h) {
        th_hem_state_t boundary;
        feenox_call(thermal_hydraulics.fluid.state_ph(state.p, node->h_bc, &boundary));
      }
      if (node->has_T || node->has_rho) {
        double T_bc = node->has_T ? node->T_bc : thermal_hydraulics.fluid.T_from_p_rho(state.p, node->rho_bc);
        th_state_t boundary;
        feenox_call(thermal_hydraulics_liquid_state(state.p, T_bc, &boundary));
        if (node->has_rho && fabs(boundary.rho/node->rho_bc-1) > 1e-8) {
          feenox_push_error_message("HEM could not invert the subcooled-liquid density boundary at node %ld", feenox.pde.mesh->node[j].tag);
          return FEENOX_ERROR;
        }
      }
    }
    for (th_heat_structure_t *hs = thermal_hydraulics.heat_structures; hs != NULL; hs = hs->hh.next) {
      for (size_t i = 0; i < hs->nr; i++) {
        x[TH_SOLID(hs,j,i)] = x[TH_STATE(j)];
      }
    }
  }
  for (size_t k = 0; k < thermal_hydraulics.n_pipes; k++) {
    x[TH_MDOT(k)] = mdot_sign*mdot_guess;
  }
  if (thermal_hydraulics.hem) {
    feenox_call(thermal_hydraulics_branch_flow_guess(x));
  }
  if (mdot_guess == 0) {
    // At rest the quadratic pressure-loss and stagnation terms have zero
    // derivative. Seed pressure-driven components to avoid a singular first
    // Newton step, independently of pipe element orientations.
    size_t *queue = NULL, *distance = NULL;
    feenox_check_alloc(queue = calloc(thermal_hydraulics.n_nodes, sizeof(size_t)));
    feenox_check_alloc(distance = calloc(thermal_hydraulics.n_nodes, sizeof(size_t)));
    for (size_t root = 0; root < thermal_hydraulics.n_nodes; root++) {
      th_node_t *inlet = &thermal_hydraulics.nodes[root];
      int static_hem = thermal_hydraulics.hem && inlet->has_p;
      if ((!inlet->has_p0 && !static_hem) || distance[root] != 0) continue;
      size_t count = 1;
      queue[0] = root;
      distance[root] = 1;
      double outlet_pressure = 0;
      size_t n_outlets = 0;
      double resistance = 0;
      int plain_pipe = 1;
      for (size_t head = 0; head < count; head++) {
        size_t j = queue[head];
        th_node_t *node = &thermal_hydraulics.nodes[j];
        if (node->has_p && (!static_hem || j != root)) {
          outlet_pressure += node->p_bc;
          n_outlets++;
        }
        if (node->n_pipes > 2) plain_pipe = 0;
        for (size_t i = 0; i < node->n_pipes; i++) {
          th_pipe_t *pipe = &thermal_hydraulics.pipes[node->pipe[i]];
          size_t other = pipe->a == j ? pipe->b : pipe->a;
          if (distance[other] == 0) {
            distance[other] = distance[j]+1;
            queue[count++] = other;
            if (static_hem) {
              th_pipe_t *pipe = &thermal_hydraulics.pipes[node->pipe[i]];
              th_hem_state_t state_a, state_b;
              int error = thermal_hydraulics_state(x, pipe->a, &state_a);
              if (error == FEENOX_OK) error = thermal_hydraulics_state(x, pipe->b, &state_b);
              if (error != FEENOX_OK) {
                feenox_free(queue);
                feenox_free(distance);
                return error;
              }
              double rho = 0.5*(state_a.state.rho+state_b.state.rho);
              resistance += pipe->f*pipe->L/pipe->D_h/(2*rho*pipe->A*pipe->A);
            }
          }
        }
      }
      if (n_outlets == 0) continue;
      if (static_hem && (!plain_pipe || n_outlets != 1)) continue;
      double dp = (static_hem ? inlet->p_bc : inlet->p0_bc)-outlet_pressure/n_outlets;
      double seed = 0;
      if (static_hem) {
        seed = sqrt(fabs(dp)/resistance);
      } else {
        double rho0 = thermal_hydraulics.fluid.state_pT(inlet->p0_bc, inlet->T0_bc).rho;
        seed = inlet->A*sqrt(2*rho0*fabs(dp));
      }
      if (dp < 0) seed = -seed;
      for (size_t head = 0; head < count; head++) {
        th_node_t *node = &thermal_hydraulics.nodes[queue[head]];
        for (size_t i = 0; i < node->n_pipes; i++) {
          size_t k = node->pipe[i];
          th_pipe_t *pipe = &thermal_hydraulics.pipes[k];
          x[TH_MDOT(k)] = distance[pipe->b] > distance[pipe->a] ? seed :
                          distance[pipe->b] < distance[pipe->a] ? -seed : 0;
        }
      }
    }
    feenox_free(queue);
    feenox_free(distance);
  }
  return FEENOX_OK;
}

// the jacobian is computed by finite differences with coloring
// so we only need to provide the non-zero structure of dF/dx + s*dF/dx_dot
Mat feenox_problem_create_jacobian_thermal_hydraulics(const char *name) {
  
  size_t N = thermal_hydraulics.n_nodes;
  PetscInt size = feenox.pde.size_global;
  
  PetscInt *nnz = NULL;
  feenox_check_alloc_null(nnz = calloc(size, sizeof(PetscInt)));
  for (size_t j = 0; j < N; j++) {
    // own p & T, M & U, plus mdot and p & T of the neighbor for each pipe
    // (merged points only couple to their representative's p & T)
    nnz[TH_P(j)] = nnz[TH_STATE(j)] = 6 + 3*thermal_hydraulics.nodes[j].n_pipes;
    nnz[TH_MASS(j)] = 3;
    nnz[TH_ENERGY(j)] = 3 + thermal_hydraulics.nodes[j].n_pipes;
    for (th_heat_structure_t *hs = thermal_hydraulics.heat_structures; hs != NULL; hs = hs->hh.next) {
      nnz[TH_STATE(j)]++;
      for (size_t i = 0; i < hs->nr; i++) {
        nnz[TH_SOLID(hs,j,i)] = 5+thermal_hydraulics.nodes[j].n_pipes;
      }
    }
  }
  for (size_t k = 0; k < thermal_hydraulics.n_pipes; k++) {
    th_pipe_t *pipe = &thermal_hydraulics.pipes[k];
    nnz[TH_MDOT(k)] = GSL_MIN(size, 5+thermal_hydraulics.nodes[pipe->a].n_pipes+thermal_hydraulics.nodes[pipe->b].n_pipes);
  }
  Mat J = NULL;
  petsc_call_null(MatCreateSeqAIJ(PETSC_COMM_WORLD, size, size, 0, nnz, &J));
  feenox_free(nnz);
  if (name != NULL) {
    petsc_call_null(PetscObjectSetName((PetscObject)J, name));
  }
  if (thermal_hydraulics_fill_jacobian_pattern(J) != FEENOX_OK) {
    return NULL;
  }
  return J;
}

static int thermal_hydraulics_fill_jacobian_pattern(Mat J) {
  size_t N = thermal_hydraulics.n_nodes;
  for (size_t j = 0; j < N; j++) {
    th_node_t *node = &thermal_hydraulics.nodes[j];
    for (int row_offset = 0; row_offset < 2; row_offset++) {
      PetscInt row = 2*j + row_offset;
      PetscInt cols[4] = {TH_P(j), TH_STATE(j), TH_MASS(j), TH_ENERGY(j)};
      PetscScalar zeros[4] = {0, 0, 0, 0};
      petsc_call(MatSetValues(J, 1, &row, 4, cols, zeros, INSERT_VALUES));
      if (node->alias != j) {
        petsc_call(MatSetValue(J, row, TH_P(node->alias), 0, INSERT_VALUES));
        petsc_call(MatSetValue(J, row, TH_STATE(node->alias), 0, INSERT_VALUES));
      }
      for (size_t i = 0; i < node->n_pipes; i++) {
        th_pipe_t *pipe = &thermal_hydraulics.pipes[node->pipe[i]];
        size_t other = (pipe->a == j) ? pipe->b : pipe->a;
        petsc_call(MatSetValue(J, row, TH_MDOT(node->pipe[i]), 0, INSERT_VALUES));
        petsc_call(MatSetValue(J, row, TH_P(other), 0, INSERT_VALUES));
        petsc_call(MatSetValue(J, row, TH_STATE(other), 0, INSERT_VALUES));
      }
    }
    // the conserved variables depend on the local state (and on the port flows of junctions)
    for (int row_offset = 0; row_offset < 2; row_offset++) {
      PetscInt row = (row_offset == 0) ? TH_MASS(j) : TH_ENERGY(j);
      PetscInt cols[3] = {row, TH_P(j), TH_STATE(j)};
      PetscScalar zeros[3] = {0, 0, 0};
      petsc_call(MatSetValues(J, 1, &row, 3, cols, zeros, INSERT_VALUES));
    }
    for (size_t i = 0; i < node->n_pipes; i++) {
      petsc_call(MatSetValue(J, TH_ENERGY(j), TH_MDOT(node->pipe[i]), 0, INSERT_VALUES));
    }
  }
  for (size_t k = 0; k < thermal_hydraulics.n_pipes; k++) {
    th_pipe_t *pipe = &thermal_hydraulics.pipes[k];
    PetscInt row = TH_MDOT(k);
    PetscInt cols[5] = {TH_P(pipe->a), TH_STATE(pipe->a), TH_P(pipe->b), TH_STATE(pipe->b), TH_MDOT(k)};
    PetscScalar zeros[5] = {0, 0, 0, 0, 0};
    petsc_call(MatSetValues(J, 1, &row, 5, cols, zeros, INSERT_VALUES));
    for (int side = 0; side < 2; side++) {
      th_node_t *node = &thermal_hydraulics.nodes[side == 0 ? pipe->a : pipe->b];
      for (size_t i = 0; i < node->n_pipes; i++) {
        petsc_call(MatSetValue(J, row, TH_MDOT(node->pipe[i]), 0, INSERT_VALUES));
      }
    }
  }
  for (th_heat_structure_t *hs = thermal_hydraulics.heat_structures; hs != NULL; hs = hs->hh.next) {
    size_t nr = hs->nr;
    for (size_t j = 0; j < N; j++) {
      if (!hs->exchanger) {
        petsc_call(MatSetValue(J, TH_STATE(j), TH_SOLID(hs,j,nr-1), 0, INSERT_VALUES));
      }
      for (size_t i = 0; i < nr; i++) {
        PetscInt row = TH_SOLID(hs,j,i);
        petsc_call(MatSetValue(J, row, row, 0, INSERT_VALUES));
        petsc_call(MatSetValue(J, row, TH_STATE(j), 0, INSERT_VALUES));
        if (i > 0) petsc_call(MatSetValue(J, row, TH_SOLID(hs,j,i-1), 0, INSERT_VALUES));
        if (i+1 < nr) petsc_call(MatSetValue(J, row, TH_SOLID(hs,j,i+1), 0, INSERT_VALUES));
        th_node_t *node = &thermal_hydraulics.nodes[j];
        for (size_t l = 0; l < node->n_pipes; l++) {
          th_pipe_t *pipe = &thermal_hydraulics.pipes[node->pipe[l]];
          size_t other = pipe->a == j ? pipe->b : pipe->a;
          petsc_call(MatSetValue(J, row, TH_SOLID(hs,other,i), 0, INSERT_VALUES));
        }
      }
      if (hs->exchanger) {
        for (size_t j = 0; j < N; j++) {
          if (hs->node_length[j] == 0) continue;
          size_t m = hs->partner[j];
          petsc_call(MatSetValue(J, TH_STATE(j), TH_SOLID(hs,j,0), 0, INSERT_VALUES));
          petsc_call(MatSetValue(J, TH_STATE(m), TH_SOLID(hs,j,nr-1), 0, INSERT_VALUES));
          petsc_call(MatSetValue(J, TH_SOLID(hs,j,nr-1), TH_STATE(m), 0, INSERT_VALUES));
        }
      }
    }
  }
  petsc_call(MatAssemblyBegin(J, MAT_FINAL_ASSEMBLY));
  petsc_call(MatAssemblyEnd(J, MAT_FINAL_ASSEMBLY));
  
  return FEENOX_OK;
}
static int thermal_hydraulics_solid_residual(th_heat_structure_t *hs, const PetscScalar *x, const PetscScalar *x_dot, PetscScalar *r) {
  double scale = thermal_hydraulics.mdot_ref*thermal_hydraulics.h_ref;
  double q = hs->exchanger ? 0 : hs->power/(hs->rod_count*hs->length*M_PI*gsl_pow_2(hs->radius[hs->fuel_surface]));
  for (size_t j = 0; j < thermal_hydraulics.n_nodes; j++) {
    double L = hs->node_length[j];
    for (size_t i = 0; i < hs->nr; i++) {
      r[TH_SOLID(hs,j,i)] = L > 0 ? 0 : (x[TH_SOLID(hs,j,i)]-x[TH_STATE(j)])/1000;
    }
    if (L == 0) continue;
    for (size_t i = 0; i+1 < hs->nr; i++) {
      int l = hs->layer[i];
      double dr = hs->radius[i+1]-hs->radius[i];
      double conductance = hs->exchanger && hs->plate ? hs->depth*hs->k[l]/dr :
                           (hs->exchanger ? 1 : hs->rod_count)*M_PI*hs->k[l]*(hs->radius[i]+hs->radius[i+1])/dr;
      double heat = conductance*L*(x[TH_SOLID(hs,j,i+1)]-x[TH_SOLID(hs,j,i)]);
      r[TH_SOLID(hs,j,i)] += heat/scale;
      r[TH_SOLID(hs,j,i+1)] -= heat/scale;
      for (int side = 0; side < 2; side++) {
        size_t row = TH_SOLID(hs,j,i+side);
        double V = thermal_hydraulics_radial_weight(hs, i, side)*L;
        if (l == 0) r[row] += q*V/scale;
        if (x_dot != NULL) {
          r[row] -= hs->rho[l]*hs->cp[l]*V*x_dot[row]/scale;
        }
      }
    }
  }
  if (hs->axial_conduction) {
    for (size_t k = 0; k < thermal_hydraulics.n_pipes; k++) {
      th_pipe_t *pipe = &thermal_hydraulics.pipes[k];
      if (pipe->element->physical_group != hs->group) continue;
      for (size_t i = 0; i+1 < hs->nr; i++) {
        for (int side = 0; side < 2; side++) {
          double conductance = hs->k[hs->layer[i]]*thermal_hydraulics_radial_weight(hs, i, side)/pipe->L;
          size_t a = TH_SOLID(hs,pipe->a,i+side), b = TH_SOLID(hs,pipe->b,i+side);
          double heat = conductance*(x[b]-x[a]);
          r[a] += heat/scale;
          r[b] -= heat/scale;
        }
      }
    }
  }
  return FEENOX_OK;
}

// F(t, x, x_dot) with x_dot = NULL in steady state
int feenox_problem_residual_thermal_hydraulics(double t, Vec X, Vec X_dot, Vec R, int *domain_error) {
  
  // the time integrator might evaluate the residual at times other than the step's
  if (t != thermal_hydraulics.t_properties) {
    feenox_call(thermal_hydraulics_update());
  }
  if (thermal_hydraulics.hem && X_dot != NULL && feenox.pde.ts != NULL) {
    PetscReal dt;
    petsc_call(TSGetTimeStep(feenox.pde.ts, &dt));
    if (!isfinite(dt) || dt <= 0) {
      feenox_push_error_message("HEM inventory normalization requires a finite positive timestep");
      return FEENOX_ERROR;
    }
    thermal_hydraulics.conserved_dt = dt;
  }
  
  const PetscScalar *x = NULL;
  const PetscScalar *x_dot = NULL;
  PetscScalar *r = NULL;
  petsc_call(VecGetArrayRead(X, &x));
  if (X_dot != NULL) {
    petsc_call(VecGetArrayRead(X_dot, &x_dot));
  }
  petsc_call(VecGetArray(R, &r));
  
  int error = thermal_hydraulics_residual_arrays(x, x_dot, r, domain_error);
  
  petsc_call(VecRestoreArray(R, &r));
  if (X_dot != NULL) {
    petsc_call(VecRestoreArrayRead(X_dot, &x_dot));
  }
  petsc_call(VecRestoreArrayRead(X, &x));
  if (error == FEENOX_OK && !*domain_error && X_dot != NULL && thermal_hydraulics_snapshot_active != NULL) {
    feenox_call(thermal_hydraulics_snapshot_write(thermal_hydraulics_snapshot_active, t, X, X_dot, R));
  }
  
  return error;
}

#if PETSC_VERSION_LT(3,25,0)
static PetscErrorCode thermal_hydraulics_snapshot_destroy(void **ctx) {
  th_snapshot_t *snapshot = *ctx;
#else
static PetscErrorCode thermal_hydraulics_snapshot_destroy(PetscCtxRt ctx) {
  th_snapshot_t *snapshot = ctx;
#endif
  petsc_call(VecDestroy(&snapshot->previous));
  petsc_call(VecDestroy(&snapshot->older));
  petsc_call(VecDestroy(&snapshot->initial));
  petsc_call(VecDestroy(&snapshot->initial_dot));
  free(snapshot);
#if PETSC_VERSION_LT(3,25,0)
  *ctx = NULL;
#endif
  return PETSC_SUCCESS;
}

static PetscErrorCode thermal_hydraulics_snapshot_monitor(SNES snes, PetscInt iteration, PetscReal norm, void *ctx) {
  th_snapshot_t *snapshot = ctx;
  PetscBool beuler = PETSC_FALSE;
  petsc_call(PetscObjectTypeCompare((PetscObject)snapshot->ts, TSBEULER, &beuler));
  if (!beuler) {
    feenox_push_error_message("thermal-hydraulics snapshot capture currently requires --ts_type=beuler");
    return FEENOX_ERROR;
  }
  Vec x, previous, r;
  PetscReal previous_time;
  petsc_call(SNESGetSolution(snes, &x));
  petsc_call(TSGetSolution(snapshot->ts, &previous));
  petsc_call(TSGetTime(snapshot->ts, &previous_time));
  if (snapshot->initial == NULL) {
    petsc_call(VecDuplicate(x, &snapshot->older));
    petsc_call(VecDuplicate(x, &snapshot->previous));
    petsc_call(VecDuplicate(x, &snapshot->initial));
    petsc_call(VecDuplicate(x, &snapshot->initial_dot));
    petsc_call(VecCopy(previous, snapshot->previous));
    petsc_call(VecCopy(previous, snapshot->older));
    snapshot->previous_time = previous_time;
  }
  snapshot->iteration = iteration;
  if (iteration == 0) {
    if (previous_time > snapshot->previous_time) {
      petsc_call(VecCopy(snapshot->previous, snapshot->older));
      snapshot->previous_dt = previous_time-snapshot->previous_time;
      snapshot->previous_time = previous_time;
    }
    petsc_call(VecCopy(previous, snapshot->previous));
    petsc_call(VecCopy(x, snapshot->initial));
  }
  petsc_call(VecDuplicate(x, &r));
  // Re-evaluate the accepted Newton iterate, not the last finite-difference or line-search trial.
  thermal_hydraulics_snapshot_active = snapshot;
  PetscErrorCode error = SNESComputeFunction(snes, x, r);
  thermal_hydraulics_snapshot_active = NULL;
  petsc_call(VecDestroy(&r));
  return error;
}

static int thermal_hydraulics_snapshot_model(Vec *model, int version) {
  for (size_t j = 0; j < thermal_hydraulics.n_nodes; j++) {
    if (thermal_hydraulics.nodes[j].alias != j) {
      feenox_push_error_message("thermal-hydraulics snapshots do not support merged nodes");
      return FEENOX_ERROR;
    }
  }
  PetscInt size = 3 + (version == 2 ? 19 : 20)*thermal_hydraulics.n_nodes + 12*thermal_hydraulics.n_pipes;
  petsc_call(VecCreateSeq(PETSC_COMM_SELF, size, model));
  PetscScalar *v = NULL;
  petsc_call(VecGetArray(*model, &v));
  PetscInt n = 0;
  for (int d = 0; d < 3; d++) v[n++] = feenox_var_value(thermal_hydraulics.g[d]);
  for (size_t j = 0; j < thermal_hydraulics.n_nodes; j++) {
    th_node_t *node = &thermal_hydraulics.nodes[j];
    for (int d = 0; d < 3; d++) v[n++] = feenox.pde.mesh->node[j].x[d];
    v[n++] = node->V; v[n++] = node->Q; v[n++] = node->A;
    v[n++] = node->has_p; v[n++] = node->p_bc;
    v[n++] = node->has_T; v[n++] = node->T_bc;
    v[n++] = node->has_rho; v[n++] = node->rho_bc;
    v[n++] = node->has_h; v[n++] = node->h_bc;
    v[n++] = node->has_v; v[n++] = node->v_bc;
    v[n++] = node->has_mdot; v[n++] = node->mdot_bc;
    v[n++] = node->alias;
  }
  for (size_t k = 0; k < thermal_hydraulics.n_pipes; k++) {
    th_pipe_t *pipe = &thermal_hydraulics.pipes[k];
    v[n++] = pipe->a; v[n++] = pipe->b;
    v[n++] = pipe->L; v[n++] = pipe->A; v[n++] = pipe->D_h; v[n++] = pipe->f;
    for (int d = 0; d < 3; d++) v[n++] = pipe->dx[d];
    v[n++] = pipe->P_h; v[n++] = pipe->q_wall; v[n++] = pipe->f_given;
  }
  if (version >= 3) {
    for (size_t j = 0; j < thermal_hydraulics.n_nodes; j++) v[n++] = thermal_hydraulics.nodes[j].h_origin;
  }
  petsc_call(VecRestoreArray(*model, &v));
  return FEENOX_OK;
}

static int thermal_hydraulics_snapshot_write(th_snapshot_t *snapshot, double t, Vec x, Vec x_dot, Vec r) {
  Vec metadata, model;
  PetscReal previous_time, dt;
  petsc_call(TSGetTime(snapshot->ts, &previous_time));
  petsc_call(TSGetTimeStep(snapshot->ts, &dt));
  if (snapshot->iteration == 0) {
    petsc_call(VecCopy(x_dot, snapshot->initial_dot));
  }
  petsc_call(VecCreateSeq(PETSC_COMM_SELF, 12, &metadata));
  PetscScalar *m = NULL;
  petsc_call(VecGetArray(metadata, &m));
  m[0] = 4; m[1] = thermal_hydraulics.n_nodes; m[2] = thermal_hydraulics.n_pipes;
  m[3] = feenox.pde.size_global; m[4] = t; m[5] = previous_time; m[6] = dt;
  m[7] = snapshot->iteration;
  m[8] = thermal_hydraulics.p_ref; m[9] = thermal_hydraulics.mdot_ref; m[10] = thermal_hydraulics.h_ref;
  m[11] = snapshot->previous_dt;
  petsc_call(VecRestoreArray(metadata, &m));
  feenox_call(thermal_hydraulics_snapshot_model(&model, 4));
  PetscViewer viewer;
  petsc_call(PetscViewerBinaryOpen(PETSC_COMM_SELF, snapshot->path, FILE_MODE_WRITE, &viewer));
  petsc_call(PetscViewerBinarySetSkipInfo(viewer, PETSC_TRUE));
  Vec vectors[] = {metadata, model, snapshot->previous, snapshot->initial, snapshot->initial_dot, x, x_dot, r, snapshot->older};
  for (size_t i = 0; i < sizeof(vectors)/sizeof(vectors[0]); i++) {
    petsc_call(VecView(vectors[i], viewer));
  }
  petsc_call(PetscViewerDestroy(&viewer));
  petsc_call(VecDestroy(&metadata));
  petsc_call(VecDestroy(&model));
  return FEENOX_OK;
}

static int thermal_hydraulics_snapshot_report(const char *label, Vec X, Vec X_dot, Vec R) {
  const PetscScalar *x, *x_dot, *r;
  petsc_call(VecGetArrayRead(X, &x));
  petsc_call(VecGetArrayRead(X_dot, &x_dot));
  petsc_call(VecGetArrayRead(R, &r));
  const char *names[] = {"mass", "pressure_bc", "energy", "momentum", "mass_definition", "energy_definition"};
  const char *units[] = {"kg/s", "Pa", "W", "Pa", "kg", "J"};
  double squares[6] = {0}, maxima[6] = {0}, physical[6] = {0};
  PetscInt rows[6] = {-1,-1,-1,-1,-1,-1}, counts[6] = {0};
  for (PetscInt row = 0; row < feenox.pde.size_global; row++) {
    size_t j = 0;
    int block;
    double scale;
    if (row < 2*thermal_hydraulics.n_nodes) {
      j = row/2;
      block = row%2 ? 2 : (thermal_hydraulics.nodes[j].has_p ? 1 : 0);
      scale = block == 2 ? thermal_hydraulics.mdot_ref*thermal_hydraulics.h_ref :
              (block == 1 ? thermal_hydraulics.p_ref : thermal_hydraulics.mdot_ref);
    } else if (row < TH_MASS(0)) {
      block = 3; scale = thermal_hydraulics.p_ref;
    } else if (row < TH_ENERGY(0)) {
      j = row-TH_MASS(0); block = 4;
      double energy_scale;
      thermal_hydraulics_inventory_scales(&thermal_hydraulics.nodes[j], &scale, &energy_scale);
    } else {
      j = row-TH_ENERGY(0); block = 5;
      double mass_scale;
      thermal_hydraulics_inventory_scales(&thermal_hydraulics.nodes[j], &mass_scale, &scale);
    }
    double value = fabs(r[row]);
    counts[block]++;
    squares[block] += value*value;
    if (rows[block] < 0 || value > maxima[block]) {
      maxima[block] = value; rows[block] = row;
    }
    physical[block] = fmax(physical[block], value*scale);
    PetscInt entity = block == 3 ? row-TH_MDOT(0) : (PetscInt)j;
    size_t location = block == 3 ? thermal_hydraulics.pipes[entity].a : j;
    double *xyz = feenox.pde.mesh->node[location].x;
    printf("TH_ROW %s %s %" PetscInt_FMT " %" PetscInt_FMT " %.17g %.17g %.17g %.17g %.17g\n",
           label, names[block], row, entity, xyz[0], xyz[1], xyz[2], (double)r[row], (double)r[row]*scale);
  }
  for (int b = 0; b < 6; b++) {
    printf("TH_BLOCK %s %s count=%" PetscInt_FMT " l2=%.17g linf=%.17g row=%" PetscInt_FMT " physical_linf=%.17g unit=%s\n",
           label, names[b], counts[b], sqrt(squares[b]), maxima[b], rows[b], physical[b], units[b]);
  }
  for (size_t j = 0; j < thermal_hydraulics.n_nodes; j++) {
    th_hem_state_t state;
    feenox_call(thermal_hydraulics_state(x, j, &state));
    double origin = thermal_hydraulics.nodes[j].h_origin;
    printf("TH_STATE %s %zu p=%.17g h=%.17g rho=%.17g quality=%.17g Mdot=%.17g Udot=%.17g Edot=%.17g h_origin=%.17g\n",
           label, j, (double)x[TH_P(j)], (double)x[TH_STATE(j)], state.state.rho,
           state.quality, (double)x_dot[TH_MASS(j)], (double)(x_dot[TH_ENERGY(j)]+origin*x_dot[TH_MASS(j)]),
           (double)x_dot[TH_ENERGY(j)], origin);
  }
  for (size_t k = 0; k < thermal_hydraulics.n_pipes; k++) {
    printf("TH_PIPE %s %zu a=%zu b=%zu mdot=%.17g mdot_dot=%.17g residual_Pa=%.17g\n",
           label, k, thermal_hydraulics.pipes[k].a, thermal_hydraulics.pipes[k].b,
           (double)x[TH_MDOT(k)], (double)x_dot[TH_MDOT(k)], (double)r[TH_MDOT(k)]*thermal_hydraulics.p_ref);
  }
  petsc_call(VecRestoreArrayRead(R, &r));
  petsc_call(VecRestoreArrayRead(X_dot, &x_dot));
  petsc_call(VecRestoreArrayRead(X, &x));
  return FEENOX_OK;
}

static int thermal_hydraulics_snapshot_reconstruct(Vec X, Vec Previous, double dt, Vec reconstructed) {
  petsc_call(VecCopy(X, reconstructed));
  const PetscScalar *x, *previous;
  PetscScalar *out;
  petsc_call(VecGetArrayRead(X, &x));
  petsc_call(VecGetArrayRead(Previous, &previous));
  petsc_call(VecGetArray(reconstructed, &out));
  size_t K = thermal_hydraulics.n_pipes;
  size_t *nodes = NULL, *pipes = NULL;
  int *visited = NULL;
  feenox_check_alloc(nodes = calloc(K+1, sizeof(*nodes)));
  feenox_check_alloc(pipes = calloc(K, sizeof(*pipes)));
  feenox_check_alloc(visited = calloc(K, sizeof(*visited)));
  for (size_t j = 0; j < thermal_hydraulics.n_nodes; j++) {
    th_node_t *start = &thermal_hydraulics.nodes[j];
    if (start->n_pipes == 2) continue;
    for (size_t p = 0; p < start->n_pipes; p++) {
      size_t k = start->pipe[p];
      if (visited[k]) continue;
      size_t n = 0, node = j;
      nodes[0] = node;
      do {
        visited[k] = 1;
        pipes[n++] = k;
        th_pipe_t *pipe = &thermal_hydraulics.pipes[k];
        node = pipe->a == node ? pipe->b : pipe->a;
        nodes[n] = node;
        th_node_t *next = &thermal_hydraulics.nodes[node];
        if (next->n_pipes != 2) break;
        k = next->pipe[next->pipe[0] == k ? 1 : 0];
      } while (n < K);
      double *a = feenox.pde.mesh->node[nodes[0]].x;
      double *b = feenox.pde.mesh->node[nodes[n]].x;
      int reverse = 0;
      for (int d = 0; d < 3; d++) {
        if (a[d] != b[d]) {reverse = a[d] > b[d]; break;}
      }
      if (reverse) {
        for (size_t i = 0; i < (n+1)/2; i++) {
          size_t tmp = nodes[i]; nodes[i] = nodes[n-i]; nodes[n-i] = tmp;
        }
        for (size_t i = 0; i < n/2; i++) {
          size_t tmp = pipes[i]; pipes[i] = pipes[n-1-i]; pipes[n-1-i] = tmp;
        }
      }
      if (n < 2) {
        feenox_push_error_message("snapshot momentum reconstruction needs at least two elements per junction-to-junction or endpoint leg");
        return FEENOX_ERROR;
      }
      th_pipe_t *first = &thermal_hydraulics.pipes[pipes[0]];
      int orientation = first->a == nodes[0] ? 1 : -1;
      for (size_t i = 1; i < n; i++) {
        th_pipe_t *pipe = &thermal_hydraulics.pipes[pipes[i]];
        if ((pipe->a == nodes[i] ? 1 : -1) != orientation) {
          feenox_push_error_message("snapshot momentum reconstruction needs consistently oriented elements within each leg");
          return FEENOX_ERROR;
        }
      }
      th_hem_state_t current_state, previous_state;
      feenox_call(thermal_hydraulics_state(x, nodes[1], &current_state));
      feenox_call(thermal_hydraulics_state(previous, nodes[1], &previous_state));
      double accumulation = dt > 0 ? thermal_hydraulics.nodes[nodes[1]].V*
                                     (current_state.state.rho-previous_state.state.rho)/dt : 0;
      double mean = (x[TH_MDOT(pipes[0])]+x[TH_MDOT(pipes[1])])/2;
      out[TH_MDOT(pipes[0])] = mean+orientation*accumulation/2;
      for (size_t i = 1; i < n; i++) {
        mean = (x[TH_MDOT(pipes[i-1])]+x[TH_MDOT(pipes[i])])/2;
        out[TH_MDOT(pipes[i])] = 2*mean-out[TH_MDOT(pipes[i-1])];
      }
    }
  }
  for (size_t k = 0; k < K; k++) {
    if (!visited[k]) {
      feenox_push_error_message("snapshot momentum reconstruction does not support loops without endpoints or branching nodes");
      return FEENOX_ERROR;
    }
  }
  free(visited);
  free(pipes);
  free(nodes);
  petsc_call(VecRestoreArray(reconstructed, &out));
  petsc_call(VecRestoreArrayRead(Previous, &previous));
  petsc_call(VecRestoreArrayRead(X, &x));
  return FEENOX_OK;
}

static int thermal_hydraulics_snapshot_momentum(Vec X, Vec X_dot, Vec Previous, Vec Older, Vec R, double t, double dt, double previous_dt) {
  Vec reconstructed, old_reconstructed, reconstructed_dot, reconstructed_r;
  petsc_call(VecDuplicate(X, &reconstructed));
  petsc_call(VecDuplicate(X, &old_reconstructed));
  petsc_call(VecDuplicate(X, &reconstructed_dot));
  petsc_call(VecDuplicate(X, &reconstructed_r));
  feenox_call(thermal_hydraulics_snapshot_reconstruct(X, Previous, dt, reconstructed));
  feenox_call(thermal_hydraulics_snapshot_reconstruct(Previous, Older, previous_dt, old_reconstructed));
  petsc_call(VecWAXPY(reconstructed_dot, -1, Previous, X));
  petsc_call(VecScale(reconstructed_dot, 1/dt));
  petsc_call(VecAXPY(reconstructed_dot, -1, X_dot));
  PetscReal derivative_difference;
  petsc_call(VecNorm(reconstructed_dot, NORM_INFINITY, &derivative_difference));
  printf("TH_DERIVATIVE backward_euler_mismatch_linf=%.17g\n", (double)derivative_difference);
  petsc_call(VecCopy(X_dot, reconstructed_dot));
  const PetscScalar *current, *old;
  PetscScalar *derivative;
  petsc_call(VecGetArrayRead(reconstructed, &current));
  petsc_call(VecGetArrayRead(old_reconstructed, &old));
  petsc_call(VecGetArray(reconstructed_dot, &derivative));
  for (size_t k = 0; k < thermal_hydraulics.n_pipes; k++) {
    derivative[TH_MDOT(k)] = (current[TH_MDOT(k)]-old[TH_MDOT(k)])/dt;
  }
  petsc_call(VecRestoreArray(reconstructed_dot, &derivative));
  petsc_call(VecRestoreArrayRead(old_reconstructed, &old));
  petsc_call(VecRestoreArrayRead(reconstructed, &current));
  int domain_error = 0;
  feenox_call(feenox_problem_residual_thermal_hydraulics(t, reconstructed, reconstructed_dot, reconstructed_r, &domain_error));
  if (domain_error) {
    feenox_push_error_message("reconstructed snapshot is outside the thermodynamic domain");
    return FEENOX_ERROR;
  }
  const PetscScalar *direct, *estimated;
  petsc_call(VecGetArrayRead(R, &direct));
  petsc_call(VecGetArrayRead(reconstructed_r, &estimated));
  double direct_sum = 0, estimated_sum = 0, difference = 0;
  size_t worst = 0;
  for (size_t k = 0; k < thermal_hydraulics.n_pipes; k++) {
    double a = direct[TH_MDOT(k)]*thermal_hydraulics.p_ref;
    double b = estimated[TH_MDOT(k)]*thermal_hydraulics.p_ref;
    direct_sum += fabs(a);
    estimated_sum += fabs(b);
    if (fabs(a-b) > difference) {difference = fabs(a-b); worst = k;}
    printf("TH_MOMENTUM_PIPE %zu direct_Pa=%.17g reconstructed_Pa=%.17g\n", k, a, b);
  }
  printf("TH_MOMENTUM direct_sum_Pa=%.17g reconstructed_sum_Pa=%.17g max_difference_Pa=%.17g pipe=%zu\n",
         direct_sum, estimated_sum, difference, worst);
  petsc_call(VecRestoreArrayRead(reconstructed_r, &estimated));
  petsc_call(VecRestoreArrayRead(R, &direct));
  petsc_call(VecDestroy(&reconstructed_r));
  petsc_call(VecDestroy(&reconstructed_dot));
  petsc_call(VecDestroy(&old_reconstructed));
  petsc_call(VecDestroy(&reconstructed));
  return FEENOX_OK;
}

static int thermal_hydraulics_snapshot_replay(const char *path) {
  if (!thermal_hydraulics.hem || feenox.mpi_size != 1 || thermal_hydraulics.n_solid_unknowns != 0) {
    feenox_push_error_message("thermal-hydraulics replay requires serial HEM without heat structures");
    return FEENOX_ERROR;
  }
  PetscViewer viewer;
  petsc_call(PetscViewerBinaryOpen(PETSC_COMM_SELF, path, FILE_MODE_READ, &viewer));
  petsc_call(PetscViewerBinarySetSkipInfo(viewer, PETSC_TRUE));
  Vec vectors[9] = {NULL};
  for (int i = 0; i < 9; i++) {
    petsc_call(VecCreate(PETSC_COMM_SELF, &vectors[i]));
    petsc_call(VecLoad(vectors[i], viewer));
  }
  petsc_call(PetscViewerDestroy(&viewer));
  PetscInt size;
  petsc_call(VecGetSize(vectors[0], &size));
  if (size != 12) {
    feenox_push_error_message("invalid thermal-hydraulics snapshot metadata");
    return FEENOX_ERROR;
  }
  const PetscScalar *m;
  petsc_call(VecGetArrayRead(vectors[0], &m));
  double metadata[12];
  for (int i = 0; i < 12; i++) metadata[i] = m[i];
  petsc_call(VecRestoreArrayRead(vectors[0], &m));
  if ((metadata[0] != 2 && metadata[0] != 3 && metadata[0] != 4) || metadata[1] != thermal_hydraulics.n_nodes ||
      metadata[2] != thermal_hydraulics.n_pipes || metadata[3] != feenox.pde.size_global ||
      !isfinite(metadata[4]) || !isfinite(metadata[5]) || !(metadata[6] > 0) ||
      fabs((metadata[4]-metadata[5])/metadata[6]-1) > 1e-8 ||
      !isfinite(metadata[7]) || metadata[7] < 0 || floor(metadata[7]) != metadata[7] ||
      !(metadata[8] > 0) || !(metadata[9] > 0) || !(metadata[10] > 0) ||
      !isfinite(metadata[8]) || !isfinite(metadata[9]) || !isfinite(metadata[10]) ||
      !isfinite(metadata[11]) || metadata[11] < 0) {
    feenox_push_error_message("snapshot is incompatible with this model or is not a backward-Euler timestep");
    return FEENOX_ERROR;
  }
  for (int i = 2; i < 9; i++) {
    petsc_call(VecGetSize(vectors[i], &size));
    if (size != feenox.pde.size_global) {
      feenox_push_error_message("snapshot state vector has the wrong size");
      return FEENOX_ERROR;
    }
  }
  int version = metadata[0];
  PetscInt saved_model_size;
  petsc_call(VecGetSize(vectors[1], &saved_model_size));
  PetscInt expected_model_size = 3 + (version == 2 ? 19 : 20)*thermal_hydraulics.n_nodes + 12*thermal_hydraulics.n_pipes;
  if (saved_model_size != expected_model_size) {
    feenox_push_error_message("snapshot model vector has the wrong size");
    return FEENOX_ERROR;
  }
  const PetscScalar *saved_model;
  petsc_call(VecGetArrayRead(vectors[1], &saved_model));
  for (size_t j = 0; j < thermal_hydraulics.n_nodes; j++) {
    double origin = version == 2 ? 0 : saved_model[saved_model_size-thermal_hydraulics.n_nodes+j];
    if (!isfinite(origin)) {
      petsc_call(VecRestoreArrayRead(vectors[1], &saved_model));
      feenox_push_error_message("snapshot enthalpy origin must be finite");
      return FEENOX_ERROR;
    }
    thermal_hydraulics.nodes[j].h_origin = origin;
  }
  petsc_call(VecRestoreArrayRead(vectors[1], &saved_model));
  thermal_hydraulics.conserved_dt = version >= 4 ? metadata[6] : 0;
  feenox_special_var_value(t) = metadata[4];
  thermal_hydraulics.transient = 1;
  feenox_call(thermal_hydraulics_update());
  feenox_call(thermal_hydraulics_hem_scope());
  thermal_hydraulics.p_ref = metadata[8];
  thermal_hydraulics.mdot_ref = metadata[9];
  thermal_hydraulics.h_ref = metadata[10];
  Vec model;
  feenox_call(thermal_hydraulics_snapshot_model(&model, version));
  PetscBool equal;
  petsc_call(VecEqual(model, vectors[1], &equal));
  petsc_call(VecDestroy(&model));
  if (!equal) {
    feenox_push_error_message("snapshot geometry, material properties or boundary conditions do not match this input");
    return FEENOX_ERROR;
  }
  Vec r;
  petsc_call(VecDuplicate(vectors[5], &r));
  int domain_error = 0;
  feenox_call(feenox_problem_residual_thermal_hydraulics(metadata[4], vectors[5], vectors[6], r, &domain_error));
  if (domain_error) {
    feenox_push_error_message("snapshot iterate is outside the thermodynamic domain");
    return FEENOX_ERROR;
  }
  Vec difference;
  petsc_call(VecDuplicate(r, &difference));
  petsc_call(VecWAXPY(difference, -1, vectors[7], r));
  PetscReal mismatch, norm;
  petsc_call(VecNorm(difference, NORM_INFINITY, &mismatch));
  petsc_call(VecNorm(r, NORM_2, &norm));
  printf("TH_REPLAY time=%.17g previous_time=%.17g dt=%.17g iteration=%.0f norm=%.17g residual_mismatch=%.17g\n",
         metadata[4], metadata[5], metadata[6], metadata[7], (double)norm, (double)mismatch);
  if (mismatch != 0) {
    feenox_push_error_message("replayed residual differs from the captured residual");
    return FEENOX_ERROR;
  }
  feenox_call(thermal_hydraulics_snapshot_report("iterate", vectors[5], vectors[6], r));
  feenox_call(thermal_hydraulics_snapshot_momentum(vectors[5], vectors[6], vectors[2], vectors[8], r,
                                                metadata[4], metadata[6], metadata[11]));
  feenox_call(feenox_problem_residual_thermal_hydraulics(metadata[4], vectors[3], vectors[4], r, &domain_error));
  if (domain_error) {
    feenox_push_error_message("snapshot initial Newton state is outside the thermodynamic domain");
    return FEENOX_ERROR;
  }
  feenox_call(thermal_hydraulics_snapshot_report("initial", vectors[3], vectors[4], r));
  petsc_call(VecDestroy(&difference));
  petsc_call(VecDestroy(&r));
  for (int i = 0; i < 9; i++) petsc_call(VecDestroy(&vectors[i]));
  return FEENOX_OK;
}

static int thermal_hydraulics_residual_arrays(const PetscScalar *x, const PetscScalar *x_dot, PetscScalar *r, int *domain_error) {
  
  th_fluid_t *fluid = &thermal_hydraulics.fluid;
  double *rho = thermal_hydraulics.rho;
  double *h = thermal_hydraulics.h;
  for (th_heat_structure_t *hs = thermal_hydraulics.heat_structures; hs != NULL; hs = hs->hh.next) {
    feenox_call(thermal_hydraulics_solid_residual(hs, x, x_dot, r));
  }
  
  for (size_t j = 0; j < thermal_hydraulics.n_nodes; j++) {
    th_hem_state_t evaluated;
    int error_level = feenox.error_level;
    if (thermal_hydraulics_state(x, j, &evaluated) != FEENOX_OK) {
      // Rejected Newton trial: SNES domain reporting, not a fatal property error.
      while (feenox.error_level > error_level) feenox_pop_error_message();
      *domain_error = 1;
      return FEENOX_OK;
    }
    th_state_t state = evaluated.state;
    rho[j] = state.rho;
    h[j] = state.h;
  }
  
  // mass and energy balances at the nodes
  for (size_t j = 0; j < thermal_hydraulics.n_nodes; j++) {
    th_node_t *node = &thermal_hydraulics.nodes[j];
    double p = x[TH_P(j)];

    if (node->alias != j) {
      // a merged point carries the state of its representative node
      r[TH_P(j)] = (p - x[TH_P(node->alias)]) / thermal_hydraulics.p_ref;
      r[TH_STATE(j)] = x[TH_STATE(j)] - x[TH_STATE(node->alias)];
      r[TH_MASS(j)] = x[TH_MASS(j)];
      r[TH_ENERGY(j)] = x[TH_ENERGY(j)];
      continue;
    }
    
    // the conserved variables (they only enter the balances through their time derivatives)
    double kinetic_energy = thermal_hydraulics_junction_kinetic_energy(j, x, rho[j]);
    double mass_scale, energy_scale;
    thermal_hydraulics_inventory_scales(node, &mass_scale, &energy_scale);
    r[TH_MASS(j)] = (x[TH_MASS(j)] - node->V*rho[j]) / mass_scale;
    double relative_h = h[j]-node->h_origin;
    r[TH_ENERGY(j)] = (x[TH_ENERGY(j)] - node->V*(rho[j]*relative_h - p) - kinetic_energy) / energy_scale;

    double net_in = 0;          // net mass flow entering the node through the pipes
    double energy = node->Q;    // energy balance in W
    if (node->pump != NULL) {
      th_point_t *pump = node->pump;
      th_pipe_t *in = &thermal_hydraulics.pipes[pump->suction];
      double pump_flow = (in->b == j ? 1 : -1)*x[TH_MDOT(pump->suction)];
      energy += pump_flow*pump->specific_work;
    }
    for (size_t i = 0; i < node->n_pipes; i++) {
      size_t k = node->pipe[i];
      th_pipe_t *pipe = &thermal_hydraulics.pipes[k];
      size_t other = (pipe->a == j) ? pipe->b : pipe->a;
      double mdot_in = node->sign[i] * x[TH_MDOT(k)];
      net_in += mdot_in;
      // upwind: only incoming flows bring a different enthalpy
      if (mdot_in > 0) {
        energy += mdot_in * (h[other] - h[j]);
      }
      energy += TH_EPSILON_MDOT * (h[other] - h[j]);
      if (node->junction_group != NULL) {
        // Convert the difference in port kinetic-energy flux to enthalpy.
        energy += mdot_in*gsl_pow_2(x[TH_MDOT(k)]/(rho[j]*pipe->A))/2;
      }
      if (pipe->P_h > 0) {
        double q_wall = pipe->q_wall;
        th_heat_structure_t *hs = pipe->heat_structure;
        if (hs != NULL) {
          q_wall = pipe->h_wall*(x[TH_SOLID(hs,j,hs->nr-1)]-x[TH_STATE(j)]);
          double heat = 0.5*pipe->P_h*pipe->L*q_wall;
          r[TH_SOLID(hs,j,hs->nr-1)] -= heat/(thermal_hydraulics.mdot_ref*thermal_hydraulics.h_ref);
        } else if (pipe->has_T_wall) {
          double h_wall = thermal_hydraulics_wall_coefficient(pipe, p, x[TH_STATE(j)], x[TH_MDOT(k)]);
          if (!isfinite(h_wall) || h_wall < 0) {
            *domain_error = 1;
            return FEENOX_OK;
          }
          q_wall = h_wall*(pipe->T_wall-x[TH_STATE(j)]);
        }
        energy += 0.5*pipe->P_h*pipe->L*q_wall;
      }
    }
    
    // dU/dt-h*dM/dt = dE/dt-(h-h_origin)*dM/dt, with a fixed enthalpy origin.
    double mass_accumulation = 0;
    double energy_accumulation = 0;
    if (x_dot != NULL) {
      mass_accumulation = x_dot[TH_MASS(j)];
      energy_accumulation = x_dot[TH_ENERGY(j)] - relative_h*x_dot[TH_MASS(j)];
    }
    
    // the state of the fluid that enters through the boundary (if any)
    double mdot_bc = 0;
    double h_bc = h[j];
    double rho_bc = rho[j];
    if (node->has_p0) {
      th_state_t state = fluid->state_pT(node->p0_bc, node->T0_bc);
      h_bc = state.h;
      rho_bc = state.rho;
      if (!isfinite(h_bc) || !isfinite(rho_bc) || rho_bc <= 0 ||
          !isfinite(rho[j]) || rho[j] <= 0) {
        *domain_error = 1;
        return FEENOX_OK;
      }
    } else if (node->has_h) {
      th_hem_state_t boundary;
      int error_level = feenox.error_level;
      if (fluid->state_ph(p, node->h_bc, &boundary) != FEENOX_OK) {
        while (feenox.error_level > error_level) feenox_pop_error_message();
        *domain_error = 1;
        return FEENOX_OK;
      }
      h_bc = node->h_bc;
      rho_bc = boundary.state.rho;
    } else if (node->has_T || node->has_rho) {
      double T_bc = node->has_T ? node->T_bc : fluid->T_from_p_rho(p, node->rho_bc);
      th_state_t state;
      int error_level = feenox.error_level;
      if (thermal_hydraulics_liquid_state(p, T_bc, &state) != FEENOX_OK) {
        while (feenox.error_level > error_level) feenox_pop_error_message();
        *domain_error = 1;
        return FEENOX_OK;
      }
      if (thermal_hydraulics.hem && node->has_rho &&
          fabs(state.rho/node->rho_bc-1) > 1e-8) {
        *domain_error = 1;
        return FEENOX_OK;
      }
      h_bc = state.h;
      rho_bc = node->has_rho ? node->rho_bc : state.rho;
    }
    
    if (node->has_p || node->has_p0) {
      // the boundary provides whatever is needed to close the mass balance
      mdot_bc = mass_accumulation - net_in;
      if (node->has_p0) {
        // Low-Mach stagnation pressure uses the adjacent pipe's local velocity;
        // Convert reservoir total enthalpy to static enthalpy only for inflow.
        double v = x[TH_MDOT(node->pipe[0])] / (rho[j]*node->A);
        double dynamic_pressure = 0.5*rho[j]*v*v;
        if (!isfinite(dynamic_pressure)) {
          *domain_error = 1;
          return FEENOX_OK;
        }
        r[TH_P(j)] = (p + dynamic_pressure - node->p0_bc) / thermal_hydraulics.p_ref;
        h_bc -= 0.5*v*v;
      } else {
        r[TH_P(j)] = (p - node->p_bc) / thermal_hydraulics.p_ref;
      }
    } else {
      if (node->has_mdot) {
        mdot_bc = node->mdot_bc;
      } else if (node->has_v) {
        mdot_bc = rho_bc * node->v_bc * node->A;
      }
      r[TH_P(j)] = (net_in + mdot_bc - mass_accumulation) / thermal_hydraulics.mdot_ref;
    }
    
    if (mdot_bc > 0) {
      energy += mdot_bc * (h_bc - h[j]);
    }
    r[TH_STATE(j)] = (energy - energy_accumulation) / (thermal_hydraulics.mdot_ref * thermal_hydraulics.h_ref);
  }
  
  for (th_heat_structure_t *hs = thermal_hydraulics.heat_structures; hs != NULL; hs = hs->hh.next) {
    if (!hs->exchanger) continue;
    for (size_t j = 0; j < thermal_hydraulics.n_nodes; j++) {
      if (hs->node_length[j] == 0) continue;
      for (int side = 0; side < 2; side++) {
        double heat = thermal_hydraulics_interface_heat(hs, j, side, x) /
                      (thermal_hydraulics.mdot_ref*thermal_hydraulics.h_ref);
        size_t fluid_node = side == 0 ? j : hs->partner[j];
        r[TH_STATE(fluid_node)] += heat;
        r[TH_SOLID(hs,j,side == 0 ? 0 : hs->nr-1)] -= heat;
      }
    }
  }

  // momentum along the pipes
  double g[3];
  for (int d = 0; d < 3; d++) {
    g[d] = feenox_var_value(thermal_hydraulics.g[d]);
  }
  for (size_t k = 0; k < thermal_hydraulics.n_pipes; k++) {
    th_pipe_t *pipe = &thermal_hydraulics.pipes[k];
    size_t a = pipe->a;
    size_t b = pipe->b;
    double mdot = x[TH_MDOT(k)];
    double rho_e = 0.5*(rho[a] + rho[b]);
    double A = pipe->A;
    
    double f = pipe->f;
    if (pipe->f_given == 0) {
      double T_e = 0.5*(x[TH_STATE(a)] + x[TH_STATE(b)]);
      double Re = fabs(mdot) * pipe->D_h / (A * fluid->mu(rho_e, T_e));
      f = thermal_hydraulics_friction_churchill(Re, pipe->roughness/pipe->D_h);
    }
    
    double friction = f * pipe->L/pipe->D_h * mdot*fabs(mdot) / (2*rho_e*A*A);
    double gravity = rho_e * (g[0]*pipe->dx[0] + g[1]*pipe->dx[1] + g[2]*pipe->dx[2]);
    double acceleration = mdot*mdot/(A*A) * (1.0/rho[b] - 1.0/rho[a]);
    double inertia = (x_dot != NULL) ? pipe->L/A * x_dot[TH_MDOT(k)] : 0;
    
    double p_a = thermal_hydraulics_port_pressure(pipe, 0, x);
    double p_b = thermal_hydraulics_port_pressure(pipe, 1, x);
    r[TH_MDOT(k)] = (p_a - p_b + gravity - friction - acceleration - inertia) / thermal_hydraulics.p_ref;
  }
  
  return FEENOX_OK;
}

#endif
