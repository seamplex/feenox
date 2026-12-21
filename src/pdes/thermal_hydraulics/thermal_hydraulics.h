/*------------ -------------- -------- --- ----- ---   --       -            -
 *  feenox's routines for one-dimensional thermal-hydraulics: global header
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
#ifndef THERMAL_HYDRAULICS_H
#define THERMAL_HYDRAULICS_H

// physical types of boundary conditions
#define BC_TYPE_TH_UNDEFINED     0
#define BC_TYPE_TH_PRESSURE      1
#define BC_TYPE_TH_TEMPERATURE   2
#define BC_TYPE_TH_DENSITY       3
#define BC_TYPE_TH_VELOCITY      4
#define BC_TYPE_TH_MASS_FLOW     5
#define BC_TYPE_TH_STAGNATION_PRESSURE     6
#define BC_TYPE_TH_STAGNATION_TEMPERATURE  7
#define BC_TYPE_TH_ENTHALPY     8

// regularization flow (kg/s) used in the energy equation of stagnant nodes
#define TH_EPSILON_MDOT          1e-10

typedef struct th_fluid_t th_fluid_t;
typedef struct th_pipe_t th_pipe_t;
typedef struct th_node_t th_node_t;
typedef struct th_heat_structure_t th_heat_structure_t;
typedef struct th_point_t th_point_t;
typedef struct thermal_hydraulics_t thermal_hydraulics_t;

typedef struct {
  double p;                  // Pa
  double T;                  // K
  double rho;                // kg/m^3
  double h;                  // J/kg
} th_state_t;

typedef struct {
  th_state_t liquid;
  th_state_t vapor;
} th_saturation_t;

typedef struct {
  th_state_t state;
  double quality;             // vapor mass fraction (0/1 outside the dome)
  double void_fraction;       // vapor volume fraction, with equal phase velocities
  double u;                   // J/kg
} th_hem_state_t;

// equation of state and transport properties of the working fluid
struct th_fluid_t {
  char *name;
  th_state_t (*state_pT)(double p, double T);
  int (*saturation)(double p, th_saturation_t *saturation);
  int (*state_ph)(double p, double h, th_hem_state_t *state);
  double (*cp)(double p, double T);
  double (*mu)(double rho, double T);
  double (*k)(double p, double T);
  double (*beta)(double p, double T);
  double (*T_from_p_rho)(double p, double rho);
  double (*psat)(double T);      // NULL if not applicable
  double T_min;                  // validity range (only used for warnings)
  double T_max;
};

// a pipe segment is a 1D element (a "junction" or "flow path" in RELAP's jargon)
struct th_pipe_t {
  element_t *element;
  th_heat_structure_t *heat_structure;
  size_t a;                  // index of the start node
  size_t b;                  // index of the end node
  
  double L;                  // length
  double dx[3];              // x_b - x_a
  double A;                  // flow area
  double D_h;                // hydraulic diameter
  double roughness;          // absolute roughness
  double f;                  // fixed darcy friction factor (if f_given)
  int f_given;
  double q;                  // volumetric power (W/m^3)
  double P_h;                // heated perimeter (m)
  double T_wall;
  double q_wall;             // inward wall heat flux (W/m^2)
  double h_wall;             // prescribed heat transfer coefficient (W/m^2/K)
  int has_T_wall, has_q_wall, has_h_wall;
  double K[2];               // point-material loss coefficients at a and b
  double loss_area[2];
};

// a node is a control volume holding the scalar unknowns
struct th_node_t {
  double V;                  // volume (half of the adjacent pipes)
  double Q;                  // heat (W) deposited into the control volume
  double h_origin;           // fixed enthalpy origin for transient conserved energy U-h_origin*M
  double A;                  // area of the first adjacent pipe (used in velocity BCs)
  physical_group_t *junction_group;
  double junction_area;      // area defining the junction reference pressure
  th_point_t *pump;
  size_t alias;              // representative node of a MERGE point group (itself otherwise)

  // adjacency (CSR-like, indexes into the pipe array)
  size_t n_pipes;
  size_t *pipe;
  int *sign;                 // +1 if this node is the end node (flow positive = into the node), -1 otherwise
  
  // boundary conditions evaluated at the start of each solve
  int has_p, has_T, has_rho, has_h, has_v, has_mdot;
  double p_bc, T_bc, rho_bc, h_bc, v_bc, mdot_bc;
  int has_p0, has_T0;
  double p0_bc, T0_bc;       // paired endpoint reservoir stagnation state
};

struct th_heat_structure_t {
  char *group_name;
  int exchanger, plate;
  char *primary_name, *secondary_name;
  physical_group_t *secondary;
  expr_t thickness_expr, cells_expr, depth_expr, inner_radius_expr, axis_expr[3];
  expr_t h_expr[2], perimeter_expr[2];
  int has_perimeter[2];
  double depth, axis[3], coefficient[2], perimeter[2];
  size_t *partner;            // primary <-> secondary nodes at equal axial stations
  double *station;            // 3 coordinates per node of the exchanger stations, taken from the pipe elements (NaN if not a station)
  var_t *side_heat[2];
  char *material_name[3];
  physical_group_t *group;
  expr_t *power_expr;
  expr_t *properties[3][3];   // k, rho, cp
  double k[3], rho[3], cp[3];
  double power, length;
  double rod_count;
  int axial_conduction;
  size_t nr;
  size_t offset;
  double *radius;
  int *layer;
  double *node_length;
  var_t *heat, *energy;
  function_t *center_function, *fuel_surface_function, *clad_surface_function;
  size_t fuel_surface;
  UT_hash_handle hh;
};

typedef struct th_point_property_t {
  char *name;
  expr_t expr;
  UT_hash_handle hh;
} th_point_property_t;

struct th_point_t {
  char *group_name;
  int is_pump;
  int merge;                  // all the points in the group form a single control volume
  th_point_property_t *properties;
  expr_t head, direction[3], reverse_loss[2], area;
  int has_area;
  double specific_work, K_reverse[2], A_ref;
  size_t suction, discharge;  // incident pipe indexes, independent of element orientation
  UT_hash_handle hh;
};

struct thermal_hydraulics_t {
  int hem;
  th_fluid_t fluid;
  th_point_t *points;
  th_heat_structure_t *heat_structures;
  size_t n_solid_unknowns;
  var_t *hs_heat, *hs_energy;
  function_t *fuel_center_function, *fuel_surface_function, *clad_surface_function;
  
  // properties
  distribution_t A;
  distribution_t D;
  distribution_t D_h;
  distribution_t roughness;
  distribution_t f;
  distribution_t q;
  distribution_t P_h;
  distribution_t T_wall;
  distribution_t q_wall;
  distribution_t h_wall;
  
  // gravity
  var_t *g[3];

  // iteration-based time-step control
  var_t *dt_grow_iterations;
  var_t *dt_shrink_iterations;
  var_t *dt_factor;

  // scales of the local-error-based time-step control
  var_t *ts_scale_p;
  var_t *ts_scale_T;
  var_t *ts_scale_mdot;
  
  // mesh-based data
  size_t n_nodes;
  size_t n_pipes;
  th_pipe_t *pipes;
  th_node_t *nodes;
  
  // reference scales for the residuals
  double mdot_ref;
  double p_ref;
  double h_ref;
  double conserved_dt;       // timestep used to normalize transient HEM inventory definitions
  
  // flag for transient steps
  int transient;
  // time at which the properties and boundary conditions were evaluated
  double t_properties;
  // the initial guess is computed only once
  int guessed;
  
  // caches of nodal properties evaluated within the residual
  double *rho;
  double *h;
  
  // secondary fields
  function_t *rho_function;
  function_t *h_function;
  function_t *T_function;
  function_t *quality_function;
  function_t *void_fraction_function;
  function_t *v_function;
  function_t *mdot_function;
  
};  
extern thermal_hydraulics_t thermal_hydraulics;

// if97.c
extern th_state_t thermal_hydraulics_if97_state_pT(double p, double T);
extern th_state_t thermal_hydraulics_if97_vapor_state_pT(double p, double T);
extern int thermal_hydraulics_if97_saturation(double p, th_saturation_t *saturation);
extern int thermal_hydraulics_if97_state_ph(double p, double h, th_hem_state_t *state);
extern double thermal_hydraulics_if97_rho(double p, double T);
extern double thermal_hydraulics_if97_h(double p, double T);
extern double thermal_hydraulics_if97_cp(double p, double T);
extern double thermal_hydraulics_if97_T_from_p_rho(double p, double rho);
extern double thermal_hydraulics_iapws_mu(double rho, double T);
extern double thermal_hydraulics_if97_k(double p, double T);
extern double thermal_hydraulics_if97_beta(double p, double T);
extern double thermal_hydraulics_if97_psat(double T);

// solve.c
extern int thermal_hydraulics_init_heat_structures(void);

// friction.c
extern double thermal_hydraulics_friction_churchill(double Re, double relative_roughness);

#endif /* THERMAL_HYDRAULICS_H */
