/*------------ -------------- -------- --- ----- ---   --       -            -
 *  feenox's routines for thermal-hydraulics: water properties
 *  IAPWS-IF97 regions 1 (liquid), 2 (vapor), 4 (saturation), and HEM states
 *  IAPWS 2008 viscosity (without critical enhancement), and
 *  IAPWS 2011 thermal conductivity (industrial critical enhancement)
 *
 *  The equations and numerical coefficients are taken from the following
 *  documents of the International Association for the Properties of Water
 *  and Steam (IAPWS), which allow publication in whole or in part provided
 *  that attribution is given to IAPWS:
 *
 *   [1] IAPWS R7-97(2012), Revised Release on the IAPWS Industrial Formulation
 *       1997 for the Thermodynamic Properties of Water and Steam, IAPWS (2007).
 *       https://www.iapws.org/technical-guidance/release/IF97-Rev
 *   [2] W. Wagner et al., The IAPWS Industrial Formulation 1997 for the
 *       Thermodynamic Properties of Water and Steam,
 *       J. Eng. Gas Turbines & Power 122, 150-182 (2000).
 *   [3] IAPWS R12-08, Release on the IAPWS Formulation 2008 for the Viscosity
 *       of Ordinary Water Substance, IAPWS (2008).
 *       https://www.iapws.org/technical-guidance/release/viscosity
 *   [4] M. L. Huber et al., New International Formulation for the Viscosity
 *       of H2O, J. Phys. Chem. Ref. Data 38, 101 (2009).
 *   [5] IAPWS R15-11, Release on the IAPWS Formulation 2011 for the Thermal
 *       Conductivity of Ordinary Water Substance, IAPWS (2011).
 *       https://iapws.org/technical-guidance/release/ThCond
 *
 *  All coefficients were checked against the tables in [1], [3], and [5].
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

#define IF97_R      461.526      // J/(kg K), [1] eq. (1)
#define IF97_PSTAR1 16.53e6      // Pa, [1] eq. (7)
#define IF97_TSTAR1 1386.0       // K, [1] eq. (7)

// region 4 coefficients, [1] table 34
static const double if97_r4_n[10] = {
   0.11670521452767e4, -0.72421316703206e6, -0.17073846940092e2,
   0.12020824702470e5, -0.32325550322333e7,  0.14915108613530e2,
  -0.48232657361591e4,  0.40511340542057e6, -0.23855557567849,
   0.65017534844798e3 };

// region 1 coefficients and exponents, [1] table 2

static const int if97_r1_I[34] = {
   0,  0,  0,  0,  0,  0,  0,  0,  1,  1,  1,  1,  1,  1,  2,  2,  2,
   2,  2,  3,  3,  3,  4,  4,  4,  5,  8,  8, 21, 23, 29, 30, 31, 32 };

static const int if97_r1_J[34] = {
  -2, -1,  0,  1,  2,  3,  4,  5, -9, -7, -1,  0,  1,  3, -3,  0,  1,
   3, 17, -4,  0,  6, -5, -2, 10, -8,-11, -6,-29,-31,-38,-39,-40,-41 };

static const double if97_r1_n[34] = {
   0.14632971213167,     -0.84548187169114,     -0.37563603672040e1,
   0.33855169168385e1,   -0.95791963387872,      0.15772038513228,
  -0.16616417199501e-1,   0.81214629983568e-3,   0.28319080123804e-3,
  -0.60706301565874e-3,  -0.18990068218419e-1,  -0.32529748770505e-1,
  -0.21841717175414e-1,  -0.52838357969930e-4,  -0.47184321073267e-3,
  -0.30001780793026e-3,   0.47661393906987e-4,  -0.44141845330846e-5,
  -0.72694996297594e-15, -0.31679644845054e-4,  -0.28270797985312e-5,
  -0.85205128120103e-9,  -0.22425281908000e-5,  -0.65171222895601e-6,
  -0.14341729937924e-12, -0.40516996860117e-6,  -0.12734301741641e-8,
  -0.17424871230634e-9,  -0.68762131295531e-18,  0.14478307828521e-19,
   0.26335781662795e-22, -0.11947622640071e-22,  0.18228094581404e-23,
  -0.93537087292458e-25 };

static long double if97_pow_int(long double x, int n) {
  if (n < 0) {x = 1/x; n = -n;}
  long double result = 1;
  while (n) {
    if (n & 1) result *= x;
    n >>= 1;
    if (n) x *= x;
  }
  return result;
}

// derivatives of the dimensionless Gibbs free energy gamma(pi,tau) of region 1
static void if97_r1_gamma(double p, double T, long double *gamma_pi, long double *gamma_tau, long double *gamma_tautau, long double *gamma_pitau, long double *gamma_pipi) {
  long double pi = p/(long double)IF97_PSTAR1;
  long double tau = IF97_TSTAR1/(long double)T;
  long double a = 7.1L - pi;
  long double b = tau - 1.222L;
  
  long double g_pi = 0, g_tau = 0, g_tautau = 0, g_pitau = 0, g_pipi = 0;
  for (int i = 0; i < 34; i++) {
    int Ii = if97_r1_I[i];
    int Ji = if97_r1_J[i];
    long double n = if97_r1_n[i];
    long double aI1 = (Ii > 0) ? if97_pow_int(a, Ii-1) : 0;
    long double aI = if97_pow_int(a, Ii);
    long double bJ = if97_pow_int(b, Ji);
    long double bJ1 = if97_pow_int(b, Ji-1);
    long double bJ2 = if97_pow_int(b, Ji-2);
    
    g_pi     += -n * Ii * aI1 * bJ;
    g_tau    +=  n * aI * Ji * bJ1;
    g_tautau +=  n * aI * Ji * (Ji-1) * bJ2;
    g_pitau  += -n * Ii * aI1 * Ji * bJ1;
    if (Ii > 1) {
      g_pipi += n * Ii * (Ii-1) * if97_pow_int(a, Ii-2) * bJ;
    }
  }
  
  if (gamma_pi != NULL)     *gamma_pi = g_pi;
  if (gamma_tau != NULL)    *gamma_tau = g_tau;
  if (gamma_tautau != NULL) *gamma_tautau = g_tautau;
  if (gamma_pitau != NULL)  *gamma_pitau = g_pitau;
  if (gamma_pipi != NULL)   *gamma_pipi = g_pipi;
  
  return;
}

double thermal_hydraulics_if97_rho(double p, double T) {
  long double g_pi = 0;
  if97_r1_gamma(p, T, &g_pi, NULL, NULL, NULL, NULL);
  return IF97_PSTAR1 / ((long double)IF97_R * T * g_pi);
}

double thermal_hydraulics_if97_h(double p, double T) {
  long double g_tau = 0;
  if97_r1_gamma(p, T, NULL, &g_tau, NULL, NULL, NULL);
  return (long double)IF97_R * IF97_TSTAR1 * g_tau;
}

th_state_t thermal_hydraulics_if97_state_pT(double p, double T) {
  long double g_pi, g_tau;
  if97_r1_gamma(p, T, &g_pi, &g_tau, NULL, NULL, NULL);
  th_state_t state = {
    .p = p,
    .T = T,
    .rho = IF97_PSTAR1 / ((long double)IF97_R * T * g_pi),
    .h = (long double)IF97_R * IF97_TSTAR1 * g_tau
  };
  return state;
}

// [1] eqs. (15)-(17), tables 10 and 11 (stable vapor, not metastable vapor).
th_state_t thermal_hydraulics_if97_vapor_state_pT(double p, double T) {
  static const int J0[9] = {0, 1, -5, -4, -3, -2, -1, 2, 3};
  static const double n0[9] = {
    -0.96927686500217e1, 0.10086655968018e2, -0.56087911283020e-2,
     0.71452738081455e-1, -0.40710498223928, 0.14240819171444e1,
    -0.43839511319450e1, -0.28408632460772, 0.21268463753307e-1
  };
  static const int Ir[43] = {
    1,1,1,1,1,2,2,2,2,2,3,3,3,3,3,4,4,4,5,6,6,6,7,7,7,
    8,8,9,10,10,10,16,16,18,20,20,20,21,22,23,24,24,24
  };
  static const int J[43] = {
    0,1,2,3,6,1,2,4,7,36,0,1,3,6,35,1,2,3,7,3,16,35,0,11,25,
    8,36,13,4,10,14,29,50,57,20,35,48,21,53,39,26,40,58
  };
  static const double n[43] = {
    -0.17731742473213e-2, -0.17834862292358e-1, -0.45996013696365e-1,
    -0.57581259083432e-1, -0.50325278727930e-1, -0.33032641670203e-4,
    -0.18948987516315e-3, -0.39392777243355e-2, -0.43797295650573e-1,
    -0.26674547914087e-4, 0.20481737692309e-7, 0.43870667284435e-6,
    -0.32277677238570e-4, -0.15033924542148e-2, -0.40668253562649e-1,
    -0.78847309559367e-9, 0.12790717852285e-7, 0.48225372718507e-6,
     0.22922076337661e-5, -0.16714766451061e-10, -0.21171472321355e-2,
    -0.23895741934104e2, -0.59059564324270e-17, -0.12621808899101e-5,
    -0.38946842435739e-1, 0.11256211360459e-10, -0.82311340897998e1,
     0.19809712802088e-7, 0.10406965210174e-18, -0.10234747095929e-12,
    -0.10018179379511e-8, -0.80882908646985e-10, 0.10693031879409,
    -0.33662250574171, 0.89185845355421e-24, 0.30629316876232e-12,
    -0.42002467698208e-5, -0.59056029685639e-25, 0.37826947613457e-5,
    -0.12768608934681e-14, 0.73087610595061e-28, 0.55414715350778e-16,
    -0.94369707241210e-6
  };
  double pi = p/1e6;
  double tau = 540/T;
  double g_pi = 1/pi;
  double g_tau = 0;
  for (int i = 0; i < 9; i++) {
    g_tau += n0[i]*J0[i]*gsl_pow_int(tau, J0[i]-1);
  }
  for (int i = 0; i < 43; i++) {
    g_pi += n[i]*Ir[i]*gsl_pow_int(pi, Ir[i]-1)*gsl_pow_int(tau-0.5, J[i]);
    if (J[i] != 0) {
      g_tau += n[i]*gsl_pow_int(pi, Ir[i])*J[i]*gsl_pow_int(tau-0.5, J[i]-1);
    }
  }
  th_state_t state = {
    .p = p,
    .T = T,
    .rho = p/(IF97_R*T*pi*g_pi),
    .h = IF97_R*T*tau*g_tau
  };
  return state;
}

int thermal_hydraulics_if97_saturation(double p, th_saturation_t *saturation) {
  double p_min = thermal_hydraulics_if97_psat(273.15);
  double p_max = thermal_hydraulics_if97_psat(623.15);
  if (saturation == NULL) {
    feenox_push_error_message("HEM saturation needs an output state");
    return FEENOX_ERROR;
  }
  if (!isfinite(p) || p < p_min || p > p_max) {
    feenox_push_error_message("HEM saturation needs finite pressure in [%g, %g] Pa; IF97 region 3 is not supported", p_min, p_max);
    return FEENOX_ERROR;
  }

  // [1] eq. (31). Pin the endpoints to avoid roundoff outside regions 1/2.
  const double *n = if97_r4_n;
  // Low-quality density is sensitive to saturation-temperature roundoff.
  long double beta = sqrtl(sqrtl(p/1e6L));
  long double E = beta*beta + n[2]*beta + n[5];
  long double F = n[0]*beta*beta + n[3]*beta + n[6];
  long double G = n[1]*beta*beta + n[4]*beta + n[7];
  long double D = 2*G/(-F-sqrtl(F*F-4*E*G));
  long double sum = n[9]+D;
  double T = (sum-sqrtl(sum*sum-4*(n[8]+n[9]*D)))/2;
  if (p == p_min) T = 273.15;
  if (p == p_max) T = 623.15;
  th_saturation_t result = {
    .liquid = thermal_hydraulics_if97_state_pT(p, T),
    .vapor = thermal_hydraulics_if97_vapor_state_pT(p, T)
  };
  if (!isfinite(T) || !isfinite(result.liquid.rho) || result.liquid.rho <= 0 ||
      !isfinite(result.vapor.rho) || result.vapor.rho <= 0 ||
      !isfinite(result.liquid.h) || !isfinite(result.vapor.h) ||
      result.vapor.h <= result.liquid.h) {
    feenox_push_error_message("invalid IF97 saturation properties at %g Pa", p);
    return FEENOX_ERROR;
  }
  *saturation = result;
  return FEENOX_OK;
}

static int if97_state_from_h(double p, double h, double T_min, double T_max,
                             th_state_t (*state_pT)(double, double), th_state_t *state) {
  th_state_t low = state_pT(p, T_min);
  th_state_t high = state_pT(p, T_max);
  if (h < low.h || h > high.h) {
    feenox_push_error_message("HEM enthalpy %g J/kg at %g Pa is outside [%g, %g] J/kg for T in [%g, %g] K",
                              h, p, low.h, high.h, T_min, T_max);
    return FEENOX_ERROR;
  }
  // Enthalpy is monotone in T on each stable branch. Stay on that branch.
  for (int i = 0; i < 100; i++) {
    double T = (T_min+T_max)/2;
    th_state_t result = state_pT(p, T);
    if (T == T_min || T == T_max) {
      result = fabs(low.h-h) < fabs(high.h-h) ? low : high;
    }
    // Resolve temperature to floating-point precision so finite-difference
    // transient Jacobians do not see a fixed enthalpy-inversion noise floor.
    if (isfinite(result.h) && (result.h == h || T == T_min || T == T_max) &&
        fabs(result.h-h) <= 1e-7) {
      result.h = h;
      *state = result;
      return FEENOX_OK;
    }
    if (!isfinite(result.h)) break;
    if (result.h < h) {
      T_min = result.T;
      low = result;
    } else {
      T_max = result.T;
      high = result;
    }
  }
  feenox_push_error_message("IF97 pressure-enthalpy inversion failed at p=%g Pa, h=%g J/kg", p, h);
  return FEENOX_ERROR;
}

int thermal_hydraulics_if97_state_ph(double p, double h, th_hem_state_t *state) {
  if (state == NULL || !isfinite(h)) {
    feenox_push_error_message("HEM pressure-enthalpy evaluation needs finite enthalpy and an output state");
    return FEENOX_ERROR;
  }
  th_saturation_t saturation;
  feenox_call(thermal_hydraulics_if97_saturation(p, &saturation));
  th_hem_state_t result = {0};
  if (h < saturation.liquid.h) {
    feenox_call(if97_state_from_h(p, h, 273.15, saturation.liquid.T,
                                 thermal_hydraulics_if97_state_pT, &result.state));
  } else if (h > saturation.vapor.h) {
    feenox_call(if97_state_from_h(p, h, saturation.vapor.T, 1073.15,
                                 thermal_hydraulics_if97_vapor_state_pT, &result.state));
    result.quality = result.void_fraction = 1;
  } else {
    result.quality = (h-saturation.liquid.h)/(saturation.vapor.h-saturation.liquid.h);
    double v_liquid = (1-result.quality)/saturation.liquid.rho;
    double v_vapor = result.quality/saturation.vapor.rho;
    result.state = saturation.liquid;
    result.state.h = h;
    result.state.rho = 1/(v_liquid+v_vapor);
    result.void_fraction = v_vapor/(v_liquid+v_vapor);
  }
  result.u = result.state.h-result.state.p/result.state.rho;
  if (!isfinite(result.state.rho) || result.state.rho <= 0 || !isfinite(result.u)) {
    feenox_push_error_message("invalid HEM state at p=%g Pa, h=%g J/kg", p, h);
    return FEENOX_ERROR;
  }
  *state = result;
  return FEENOX_OK;
}

double thermal_hydraulics_if97_cp(double p, double T) {
  long double g_tautau = 0;
  if97_r1_gamma(p, T, NULL, NULL, &g_tautau, NULL, NULL);
  double tau = IF97_TSTAR1/T;
  return -IF97_R * tau*tau * g_tautau;
}

// derivative of the density with respect to temperature at constant pressure
static double if97_drhodT(double p, double T) {
  long double g_pi = 0, g_pitau = 0;
  if97_r1_gamma(p, T, &g_pi, NULL, NULL, &g_pitau, NULL);
  double pi = p/IF97_PSTAR1;
  double tau = IF97_TSTAR1/T;
  // v = R T pi g_pi / p => dv/dT = R pi / p (g_pi - tau g_pitau)
  double v = IF97_R * T * pi * g_pi / p;
  double dvdT = IF97_R * pi / p * (g_pi - tau*g_pitau);
  return -dvdT/(v*v);
}

double thermal_hydraulics_if97_beta(double p, double T) {
  return -if97_drhodT(p, T)/thermal_hydraulics_if97_rho(p, T);
}

// IAPWS-2011 [5], eqs. (15)-(26), including the industrial critical enhancement.
double thermal_hydraulics_if97_k(double p, double T) {
  // [5] tables 1 and 2.
  static const double L0[5] = {2.443221e-3, 1.323095e-2, 6.770357e-3, -3.454586e-3, 4.096266e-4};
  static const double L1[5][6] = {
    {1.60397357, -0.646013523, 0.111443906, 0.102997357, -0.0504123634, 0.00609859258},
    {2.33771842, -2.78843778, 1.53616167, -0.463045512, 0.0832827019, -0.00719201245},
    {2.19650529, -4.54580785, 3.55777244, -1.40944978, 0.275418278, -0.0205938816},
    {-1.21051378, 1.60812989, -0.621178141, 0.0716373224, 0, 0},
    {-2.7203370, 4.57586331, -3.18369245, 1.1168348, -0.19268305, 0.012913842}
  };
  // [5] table 6, indexed by density interval j, then power i.
  static const double A[5][6] = {
    {6.53786807199516, -5.61149954923348, 3.39624167361325, -2.27492629730878, 10.2631854662709, 1.97815050331519},
    {6.52717759281799, -6.30816983387575, 8.08379285492595, -9.82240510197603, 12.1358413791395, -5.54349664571295},
    {5.35500529896124, -3.96415689925446, 8.91990208918795, -12.0338729505790, 9.19494865194302, -2.16866274479712},
    {1.55225959906681, 0.464621290821181, 8.93237374861479, -11.0321960061126, 6.16780999933360, -0.965458722086812},
    {1.11999926419994, 0.595748562571649, 9.88952565078920, -10.3255051147040, 4.66861294457414, -0.503243546373828}
  };
  long double g_pi, g_tautau, g_pitau, g_pipi;
  if97_r1_gamma(p, T, &g_pi, NULL, &g_tautau, &g_pitau, &g_pipi);
  double tau = IF97_TSTAR1/T;
  double rho = IF97_PSTAR1/(IF97_R*T*g_pi);
  double cp = -IF97_R*tau*tau*g_tautau;
  double cv = cp + IF97_R*gsl_pow_2(g_pi-tau*g_pitau)/g_pipi;
  double drhodp = -g_pipi*rho/(g_pi*IF97_PSTAR1);
  double Tr = T/647.096;
  double rhor = rho/322.0;
  double sum0 = 0, sum1 = 0;
  for (int i = 0; i < 5; i++) {
    sum0 += L0[i]/gsl_pow_int(Tr, i);
    for (int j = 0; j < 6; j++) {
      sum1 += L1[i][j]*gsl_pow_int(1/Tr-1, i)*gsl_pow_int(rhor-1, j);
    }
  }
  double lambda = sqrt(Tr)/sum0 * exp(rhor*sum1);
  int j = (rhor <= 0.310559006) ? 0 : (rhor <= 0.776397516) ? 1 :
          (rhor <= 1.242236025) ? 2 : (rhor <= 1.863354037) ? 3 : 4;
  double sumA = 0;
  for (int i = 0; i < 6; i++) {
    sumA += A[j][i]*gsl_pow_int(rhor, i);
  }
  double zeta = drhodp*22.064e6/322.0;
  double delta_chi = GSL_MAX(0, rhor*(zeta-1.5/(Tr*sumA)));
  double y = 0.13/0.40 * pow(delta_chi/0.06, 0.630/1.239);
  if (y >= 1.2e-7) {
    double cvcp = cv/cp;
    double Z = 2/(M_PI*y) * ((1-cvcp)*atan(y) + cvcp*y +
                            expm1(-1/(1/y+y*y/(3*rhor*rhor))));
    double mur = thermal_hydraulics_iapws_mu(rho, T)/1e-6;
    lambda += 177.8514*rhor*(cp/461.51805)*Tr/mur*Z;
  }
  return 1e-3*lambda;
}

// inverse function T(p,rho) for region 1 using newton-raphson
double thermal_hydraulics_if97_T_from_p_rho(double p, double rho) {
  double T = 500;
  for (int k = 0; k < 100; k++) {
    double residual = thermal_hydraulics_if97_rho(p, T) - rho;
    double dT = -residual/if97_drhodT(p, T);
    T += dT;
    // keep T within a sane range so the polynomials do not blow up
    if (T < 250) {
      T = 250;
    } else if (T > 700) {
      T = 700;
    }
    if (fabs(dT) < 1e-10*T) {
      break;
    }
  }
  return T;
}

// IAPWS 2008 viscosity of water [3] eqs. (10)-(12) with mu2 = 1
// (i.e. without the critical enhancement, as allowed for industrial use)
double thermal_hydraulics_iapws_mu(double rho, double T) {
  // [3] table 1
  static const double H0[4] = {1.67752, 2.20462, 0.6366564, -0.241605};
  // [3] table 2, H1[i][j]
  static const double H1[6][7] = {
    { 5.20094e-1,  2.22531e-1, -2.81378e-1,  1.61913e-1, -3.25372e-2,  0,           0          },
    { 8.50895e-2,  9.99115e-1, -9.06851e-1,  2.57399e-1,  0,           0,           0          },
    {-1.08374,     1.88797,    -7.72479e-1,  0,           0,           0,           0          },
    {-2.89555e-1,  1.26613,    -4.89837e-1,  0,           6.98452e-2,  0,          -4.35673e-3 },
    { 0,           0,          -2.57040e-1,  0,           0,           8.72102e-3,  0          },
    { 0,           1.20573e-1,  0,           0,           0,           0,          -5.93264e-4 } };
  
  double Tbar = T/647.096;
  double rhobar = rho/322.0;
  
  double sum0 = 0;
  for (int i = 0; i < 4; i++) {
    sum0 += H0[i]/gsl_pow_int(Tbar, i);
  }
  double mu0 = 100*sqrt(Tbar)/sum0;
  
  double sum1 = 0;
  for (int i = 0; i < 6; i++) {
    double inner = 0;
    for (int j = 0; j < 7; j++) {
      inner += H1[i][j] * gsl_pow_int(rhobar-1, j);
    }
    sum1 += gsl_pow_int(1/Tbar - 1, i) * inner;
  }
  double mu1 = exp(rhobar * sum1);
  
  return 1e-6 * mu0 * mu1;
}

// IAPWS-IF97 region 4 saturation pressure as a function of temperature, [1] eqs. (29b) & (30)
double thermal_hydraulics_if97_psat(double T) {
  const double *n = if97_r4_n;
  
  double theta = T + n[8]/(T - n[9]);
  double A = theta*theta + n[0]*theta + n[1];
  double B = n[2]*theta*theta + n[3]*theta + n[4];
  double C = n[5]*theta*theta + n[6]*theta + n[7];
  return 1e6 * gsl_pow_4(2*C/(-B + sqrt(B*B - 4*A*C)));
}
