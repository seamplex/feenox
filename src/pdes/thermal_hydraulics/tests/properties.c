#include "feenox.h"
#include "../thermal_hydraulics.h"

#include <stdarg.h>

static int failures;
static char diagnostic[BUFFER_LINE_SIZE];

// Capture the production property's diagnostic without linking the solver.
void feenox_push_error_message(const char *format, ...) {
  va_list args;
  va_start(args, format);
  vsnprintf(diagnostic, sizeof(diagnostic), format, args);
  va_end(args);
}

static void close_to(const char *name, double actual, double expected, double relative, double absolute) {
  if (!isfinite(actual) || fabs(actual-expected) > absolute+relative*fabs(expected)) {
    fprintf(stderr, "%s: got %.17g, expected %.17g\n", name, actual, expected);
    failures++;
  }
}

static void success(int status) {
  if (status != FEENOX_OK || diagnostic[0] != '\0') {
    fprintf(stderr, "unexpected property error: %s\n", diagnostic);
    exit(EXIT_FAILURE);
  }
}

static void rejected(int status, const char *message) {
  if (status != FEENOX_ERROR || strstr(diagnostic, message) == NULL) {
    fprintf(stderr, "expected rejection containing '%s', got status %d: %s\n", message, status, diagnostic);
    failures++;
  }
  diagnostic[0] = '\0';
}

static void reference_states(void) {
  // IAPWS R7-97(2012), tables 5 and 15; SI units.
  const double liquid[][4] = {
    {3e6, 300, 0.00100215168, 115331.273},
    {3e6, 500, 0.00120241800, 975542.239}
  };
  const double vapor[][5] = {
    {3500, 300, 39.4913866, 2549911.45, 2411691.60},
    {3500, 700, 92.3015898, 3335683.75, 3012628.19},
    {30e6, 700, 0.00542946619, 2631494.74, 2468610.76}
  };
  for (size_t i = 0; i < sizeof(liquid)/sizeof(liquid[0]); i++) {
    th_hem_state_t state;
    success(thermal_hydraulics_if97_state_ph(liquid[i][0], liquid[i][3], &state));
    close_to("liquid p-h temperature", state.state.T, liquid[i][1], 1e-8, 0);
    close_to("liquid p-h volume", 1/state.state.rho, liquid[i][2], 1e-8, 0);
    close_to("subcooled quality", state.quality, 0, 0, 0);
    close_to("subcooled void fraction", state.void_fraction, 0, 0, 0);
  }
  for (size_t i = 0; i < sizeof(vapor)/sizeof(vapor[0]); i++) {
    th_state_t forward = thermal_hydraulics_if97_vapor_state_pT(vapor[i][0], vapor[i][1]);
    close_to("vapor volume", 1/forward.rho, vapor[i][2], 1e-8, 0);
    close_to("vapor enthalpy", forward.h, vapor[i][3], 1e-8, 0);
    close_to("vapor internal energy", forward.h-forward.p/forward.rho, vapor[i][4], 1e-8, 0);
    if (i < 2) {
      th_hem_state_t state;
      success(thermal_hydraulics_if97_state_ph(vapor[i][0], vapor[i][3], &state));
      close_to("vapor p-h temperature", state.state.T, vapor[i][1], 1e-8, 0);
      close_to("vapor p-h volume", 1/state.state.rho, vapor[i][2], 1e-8, 0);
      close_to("superheated quality", state.quality, 1, 0, 0);
      close_to("superheated void fraction", state.void_fraction, 1, 0, 0);
    }
  }

  // Region 4 verification values, tables 35 and 36.
  const double pressures[][2] = {{300, 3536.58941}, {500, 2638897.76}, {600, 12344314.6}};
  const double temperatures[][2] = {{1e5, 372.755919}, {1e6, 453.035632}, {1e7, 584.149488}};
  for (size_t i = 0; i < 3; i++) {
    close_to("saturation pressure", thermal_hydraulics_if97_psat(pressures[i][0]), pressures[i][1], 1e-8, 0);
    th_saturation_t saturation;
    success(thermal_hydraulics_if97_saturation(temperatures[i][0], &saturation));
    close_to("saturation temperature", saturation.liquid.T, temperatures[i][1], 1e-8, 0);
  }
}

static void psbt_reference_states(void) {
  // Independently evaluated with Python iapws 1.5.4 (IAPWS97) at PSBT 1.2223 conditions.
  const double p = 14.71978165e6;
  th_state_t inlet = thermal_hydraulics_if97_state_pT(p, 592.75);
  close_to("PSBT inlet enthalpy", inlet.h, 1451921.9274486953, 1e-10, 0);
  close_to("PSBT inlet density", inlet.rho, 679.01074325453624, 1e-10, 0);
  th_saturation_t saturation;
  success(thermal_hydraulics_if97_saturation(p, &saturation));
  close_to("PSBT saturation temperature", saturation.liquid.T, 613.80046720659163, 1e-10, 0);
  close_to("PSBT saturated liquid enthalpy", saturation.liquid.h, 1599142.3384945092, 1e-10, 0);
  close_to("PSBT saturated vapor enthalpy", saturation.vapor.h, 2618761.523468629, 1e-10, 0);
  close_to("PSBT saturated liquid density", saturation.liquid.rho, 608.55073639769466, 1e-10, 0);
  close_to("PSBT saturated vapor density", saturation.vapor.rho, 93.905177030159692, 1e-10, 0);
  th_hem_state_t mixture;
  success(thermal_hydraulics_if97_state_ph(p, 1645541.5880181505, &mixture));
  close_to("PSBT equilibrium quality", mixture.quality, 0.045506450062352558, 1e-10, 0);
  close_to("PSBT homogeneous density", mixture.state.rho, 487.07545883357324, 1e-10, 0);
  close_to("PSBT homogeneous void", mixture.void_fraction, 0.23603677395644185, 1e-10, 0);
}

static void equilibrium_states(void) {
  const double pressures[] = {
    thermal_hydraulics_if97_psat(273.15),
    nextafter(thermal_hydraulics_if97_psat(273.15), INFINITY),
    3500, 1e5, 1e6, 15.51e6,
    nextafter(thermal_hydraulics_if97_psat(623.15), 0),
    thermal_hydraulics_if97_psat(623.15)
  };
  const double qualities[] = {0, 1e-10, 0.1, 0.5, 0.9, 1-1e-10, 1};
  for (size_t i = 0; i < sizeof(pressures)/sizeof(pressures[0]); i++) {
    th_saturation_t saturation;
    success(thermal_hydraulics_if97_saturation(pressures[i], &saturation));
    close_to("saturation inverse", thermal_hydraulics_if97_psat(saturation.liquid.T), pressures[i], 1e-12, 0);
    close_to("phase temperature equilibrium", saturation.vapor.T, saturation.liquid.T, 0, 0);
    double previous_rho = saturation.liquid.rho;
    for (size_t j = 0; j < sizeof(qualities)/sizeof(qualities[0]); j++) {
      double x = qualities[j];
      double h = saturation.liquid.h+x*(saturation.vapor.h-saturation.liquid.h);
      th_hem_state_t mixture;
      success(thermal_hydraulics_if97_state_ph(pressures[i], h, &mixture));
      close_to("mixture quality", mixture.quality, x, 0, 1e-15);
      close_to("mixture pressure", mixture.state.p, pressures[i], 0, 0);
      close_to("mixture temperature", mixture.state.T, saturation.liquid.T, 0, 1e-9);
      close_to("mixture enthalpy", mixture.state.h, h, 0, 0);
      close_to("mixture specific volume", 1/mixture.state.rho,
               (1-x)/saturation.liquid.rho+x/saturation.vapor.rho, 1e-10, 0);
      double alpha = mixture.void_fraction;
      close_to("volume-fraction density", mixture.state.rho,
               (1-alpha)*saturation.liquid.rho+alpha*saturation.vapor.rho, 1e-9, 0);
      close_to("vapor mass fraction", alpha*saturation.vapor.rho/mixture.state.rho, x, 0, 1e-14);
      double u_liquid = saturation.liquid.h-pressures[i]/saturation.liquid.rho;
      double u_vapor = saturation.vapor.h-pressures[i]/saturation.vapor.rho;
      close_to("mixture internal energy", mixture.u, (1-x)*u_liquid+x*u_vapor, 1e-10, 1e-7);
      if (alpha < 0 || alpha > 1 || mixture.state.rho > previous_rho*(1+1e-12)) {
        fprintf(stderr, "unphysical mixture at p=%g, x=%g\n", pressures[i], x);
        failures++;
      }
      previous_rho = mixture.state.rho;
    }

    // Both branches, their temperature bounds and the approach to saturation.
    for (int branch = 0; branch < 2; branch++) {
      double lower = branch ? saturation.vapor.T : 273.15;
      double upper = branch ? 1073.15 : saturation.liquid.T;
      const double weights[] = {0, 1e-6, 0.5, 1-1e-6, 1};
      for (size_t j = 0; j < sizeof(weights)/sizeof(weights[0]); j++) {
        double T = lower+weights[j]*(upper-lower);
        th_state_t forward = branch ? thermal_hydraulics_if97_vapor_state_pT(pressures[i], T) :
                                      thermal_hydraulics_if97_state_pT(pressures[i], T);
        th_hem_state_t inverse;
        success(thermal_hydraulics_if97_state_ph(pressures[i], forward.h, &inverse));
        close_to("p-h round-trip temperature", inverse.state.T, T, 0, 1e-9);
        close_to("p-h round-trip density", inverse.state.rho, forward.rho, 1e-10, 0);
        close_to("single-phase quality limit", inverse.quality, branch, 0, 1e-14);
        close_to("single-phase void limit", inverse.void_fraction, branch, 0, 1e-14);
      }
    }
  }

  // Cross each saturation enthalpy from both sides, without quality clipping
  // turning an out-of-dome enthalpy into a saturated state.
  th_saturation_t saturation;
  success(thermal_hydraulics_if97_saturation(1e6, &saturation));
  th_hem_state_t below, above;
  success(thermal_hydraulics_if97_state_ph(1e6, saturation.liquid.h-1, &below));
  success(thermal_hydraulics_if97_state_ph(1e6, saturation.liquid.h+1, &above));
  if (!(below.state.T < above.state.T && below.quality == 0 && above.quality > 0)) {
    fprintf(stderr, "liquid-to-mixture transition failed\n");
    failures++;
  }
  success(thermal_hydraulics_if97_state_ph(1e6, saturation.vapor.h-1, &below));
  success(thermal_hydraulics_if97_state_ph(1e6, saturation.vapor.h+1, &above));
  if (!(below.state.T < above.state.T && below.quality < 1 && above.quality == 1)) {
    fprintf(stderr, "mixture-to-vapor transition failed\n");
    failures++;
  }
}

static void low_quality_pressure_precision(void) {
  const double p = 1001222.3826930613, h = 764000;
  th_hem_state_t below, above, previous;
  success(thermal_hydraulics_if97_state_ph(p-1, h, &below));
  success(thermal_hydraulics_if97_state_ph(p+1, h, &above));
  double slope = (above.state.rho-below.state.rho)/2;
  success(thermal_hydraulics_if97_state_ph(p-1e-7, h, &previous));
  for (int i = -9; i <= 10; i++) {
    th_hem_state_t current;
    success(thermal_hydraulics_if97_state_ph(p+i*1e-8, h, &current));
    double expected = slope*(current.state.p-previous.state.p);
    close_to("low-quality density pressure increment", current.state.rho-previous.state.rho,
             expected, 0.35, 0);
    previous = current;
  }
}

static void invalid_states(void) {
  const double pressures[] = {
    NAN, INFINITY, -INFINITY, 0, -1,
    nextafter(thermal_hydraulics_if97_psat(273.15), 0),
    thermal_hydraulics_if97_psat(273.15)*(1-1e-6),
    nextafter(thermal_hydraulics_if97_psat(623.15), INFINITY),
    thermal_hydraulics_if97_psat(623.15)*(1+1e-6), 22.064e6, 30e6
  };
  th_saturation_t saturation = {.liquid.p = -1};
  th_hem_state_t state = {.state.p = -1};
  for (size_t i = 0; i < sizeof(pressures)/sizeof(pressures[0]); i++) {
    rejected(thermal_hydraulics_if97_saturation(pressures[i], &saturation), "pressure");
    rejected(thermal_hydraulics_if97_state_ph(pressures[i], 1e6, &state), "pressure");
    close_to("failed saturation leaves output untouched", saturation.liquid.p, -1, 0, 0);
    close_to("failed p-h leaves output untouched", state.state.p, -1, 0, 0);
  }
  const double enthalpies[] = {NAN, INFINITY, -INFINITY, -1e9, 1e9};
  for (size_t i = 0; i < sizeof(enthalpies)/sizeof(enthalpies[0]); i++) {
    rejected(thermal_hydraulics_if97_state_ph(1e6, enthalpies[i], &state),
             isfinite(enthalpies[i]) ? "outside" : "finite enthalpy");
  }
  double h_min = thermal_hydraulics_if97_state_pT(1e6, 273.15).h;
  double h_max = thermal_hydraulics_if97_vapor_state_pT(1e6, 1073.15).h;
  rejected(thermal_hydraulics_if97_state_ph(1e6, h_min-1, &state), "outside");
  rejected(thermal_hydraulics_if97_state_ph(1e6, h_max+1, &state), "outside");
  rejected(thermal_hydraulics_if97_saturation(1e6, NULL), "output state");
  rejected(thermal_hydraulics_if97_state_ph(1e6, 1e6, NULL), "output state");
}

int main(void) {
  reference_states();
  psbt_reference_states();
  equilibrium_states();
  low_quality_pressure_precision();
  invalid_states();
  if (failures != 0) {
    fprintf(stderr, "%d thermal-hydraulics property checks failed\n", failures);
    return EXIT_FAILURE;
  }
  puts("IF97 reference states, p-h inversion, HEM phase limits and rejection contracts: PASS");
  return EXIT_SUCCESS;
}
