#include "feenox.h"
#include "../thermal_hydraulics.h"

#include <gsl/gsl_integration.h>
#include <stdarg.h>

static int quadrature_rule = GSL_INTEG_GAUSS61;

void feenox_push_error_message(const char *format, ...) {
  va_list args;
  va_start(args, format);
  vfprintf(stderr, format, args);
  va_end(args);
  fputc('\n', stderr);
}

static double density(double p, void *unused) {
  (void)unused;
  th_hem_state_t state;
  if (thermal_hydraulics_if97_state_ph(p, 1.5e6, &state) != FEENOX_OK ||
      !isfinite(state.state.rho) || state.state.rho <= 0 ||
      state.quality <= 0 || state.quality >= 1) {
    fprintf(stderr, "invalid mixture in momentum quadrature at p=%.17g\n", p);
    exit(EXIT_FAILURE);
  }
  return state.state.rho;
}

static double distance_at_pressure(double p, double flux, int acceleration,
                                   gsl_integration_workspace *workspace) {
  gsl_function function = {.function = density, .params = NULL};
  double integral, error;
  int status = gsl_integration_qag(&function, p, 1e6, 1e-8, 1e-12, 1000,
                                  quadrature_rule, workspace, &integral, &error);
  if (status != GSL_SUCCESS) {
    fprintf(stderr, "momentum quadrature failed: %s\n", gsl_strerror(status));
    exit(EXIT_FAILURE);
  }
  // Integrating (1+G^2 dv/dp) dp/ds = -f G^2 v/(2 D), with v=1/rho.
  if (acceleration) integral -= flux*flux*log(density(1e6, NULL)/density(p, NULL));
  return 2*0.1/(0.02*flux*flux)*integral;
}

static double pressure(double distance, double flux, int acceleration,
                       gsl_integration_workspace *workspace) {
  if (distance == 0) return 1e6;
  double low = 8e5, high = 1e6;
  if (distance_at_pressure(low, flux, acceleration, workspace) < distance) {
    fprintf(stderr, "momentum reference is outside its pressure bracket\n");
    exit(EXIT_FAILURE);
  }
  for (int i = 0; i < 64; i++) {
    double middle = (low+high)/2;
    if (middle == low || middle == high) break;
    if (distance_at_pressure(middle, flux, acceleration, workspace) > distance) low = middle;
    else high = middle;
  }
  return (low+high)/2;
}

int main(int argc, char **argv) {
  int generate = argc == 2 && strcmp(argv[1], "--generate") == 0;
  if (argc != 1 && !generate) {
    fprintf(stderr, "usage: %s [--generate]\n", argv[0]);
    return EXIT_FAILURE;
  }
  gsl_set_error_handler_off();
  gsl_integration_workspace *workspace = gsl_integration_workspace_alloc(1000);
  if (workspace == NULL) {
    fprintf(stderr, "cannot allocate momentum quadrature workspace\n");
    return EXIT_FAILURE;
  }
  FILE *reference = NULL;
  if (!generate) {
    quadrature_rule = GSL_INTEG_GAUSS31;
    reference = fopen("../tests/thermal-hydraulics-hem-momentum.dat", "r");
    if (reference == NULL) {
      perror("opening momentum reference");
      gsl_integration_workspace_free(workspace);
      return EXIT_FAILURE;
    }
  }
  int failed = 0;
  for (int i = 0; i <= 64; i++) {
    double s = 2.0*i/64;
    double p5 = pressure(s, 500, 1, workspace);
    double p15 = pressure(s, 1500, 1, workspace);
    if (generate) printf("%.15g %.15g %.15g\n", s, p5, p15);
    else {
      double stored_s, stored_p5, stored_p15;
      if (fscanf(reference, "%lf %lf %lf", &stored_s, &stored_p5, &stored_p15) != 3 ||
          stored_s != s || fabs(stored_p5-p5) > 1e-8 || fabs(stored_p15-p15) > 1e-8) {
        fprintf(stderr, "momentum reference mismatch at s=%.17g\n", s);
        failed = 1;
        break;
      }
    }
    if (i == 64) {
      double friction_only = pressure(s, 1500, 0, workspace);
      if (friction_only-p15 < 500) {
        fprintf(stderr, "momentum benchmark does not resolve acceleration\n");
        failed = 1;
      }
      fprintf(stderr, "HEM momentum reference: outlet5=%.12g outlet15=%.12g acceleration_effect15=%.12g Pa\n",
              p5, p15, friction_only-p15);
    }
  }
  if (reference != NULL) {
    char extra;
    if (fscanf(reference, " %c", &extra) != EOF || ferror(reference)) failed = 1;
    fclose(reference);
  }
  gsl_integration_workspace_free(workspace);
  return failed ? EXIT_FAILURE : EXIT_SUCCESS;
}
