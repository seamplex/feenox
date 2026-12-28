check_PROGRAMS += pdes/thermal_hydraulics/tests/properties
pdes_thermal_hydraulics_tests_properties_SOURCES = pdes/thermal_hydraulics/tests/properties.c \
                                                  pdes/thermal_hydraulics/if97.c
pdes_thermal_hydraulics_tests_properties_CFLAGS = $(feenox_CFLAGS) -I$(srcdir)
pdes_thermal_hydraulics_tests_properties_LDADD = $(feenox_LDADD)

.PHONY: check-thermal-hydraulics-properties
check-local: check-thermal-hydraulics-properties
check-thermal-hydraulics-properties: pdes/thermal_hydraulics/tests/properties$(EXEEXT)
	./pdes/thermal_hydraulics/tests/properties$(EXEEXT)

check_PROGRAMS += pdes/thermal_hydraulics/tests/momentum
pdes_thermal_hydraulics_tests_momentum_SOURCES = pdes/thermal_hydraulics/tests/momentum.c \
                                                pdes/thermal_hydraulics/if97.c
pdes_thermal_hydraulics_tests_momentum_CFLAGS = $(feenox_CFLAGS) -I$(srcdir)
pdes_thermal_hydraulics_tests_momentum_LDADD = $(feenox_LDADD)

.PHONY: check-thermal-hydraulics-momentum
check-local: check-thermal-hydraulics-momentum
check-thermal-hydraulics-momentum: pdes/thermal_hydraulics/tests/momentum$(EXEEXT)
	./pdes/thermal_hydraulics/tests/momentum$(EXEEXT)
