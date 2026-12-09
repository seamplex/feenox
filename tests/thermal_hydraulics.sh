#!/bin/sh
for i in . tests; do
  if [ -e ${i}/functions.sh ]; then
    . ${i}/functions.sh 
  fi
done
if [ -z "${functions_found}" ]; then
  echo "could not find functions.sh"
   exit 1
fi

checkpde thermal_hydraulics
checkgmsh

if [ ! -e ${dir}/thermal-hydraulics-tee.msh ]; then
  gmsh -v 0 -1 ${dir}/thermal-hydraulics-tee.geo || exit $?
fi

if [ ! -e ${dir}/relap7-pipe.msh ]; then
  gmsh -v 0 -1 ${dir}/relap7-pipe.geo || exit $?
fi
if [ ! -e ${dir}/thermal-hydraulics-hem-heated.msh ]; then
  gmsh -v 0 -1 ${dir}/thermal-hydraulics-hem-heated.geo || exit $?
fi
answerzero thermal-hydraulics-read-mesh.fee 1e-4
exitifwrong $?

answerzero thermal-hydraulics-tee.fee 1e-6
exitifwrong $?

checkbaseline() {
  input=$1
  tolerance=$2
  shift 2
  echo "Checking single-phase baseline: ${input} $*"
  answer=$(${feenox} ${dir}/${input} "$@") || exit $?
  result=$(${feenox} ${dir}/cmp-zero.fee "(${answer})" "${tolerance}") || exit $?
  test "${result}" = 1 || { echo "baseline error: ${answer}"; exit 1; }
}
checkbaseline thermal-hydraulics-state.fee 1e-8
checkbaseline thermal-hydraulics-state.fee 1e-8 80e6 300 0.000971180894 184142.828
checkbaseline thermal-hydraulics-state.fee 1e-8 3e6 500 0.00120241800 975542.239

checkhem() {
  echo "Comparing subcooled p,T and HEM p,h formulations: $*"
  reference=$(${feenox} ${dir}/thermal-hydraulics-hem.fee "DIM 3" "$@") || exit $?
  hem=$(${feenox} ${dir}/thermal-hydraulics-hem.fee "TWO_PHASE_MODEL HEM" "$@") || exit $?
  printf '%s\nEND_REFERENCE\n%s\n' "${reference}" "${hem}" | awk '
    /^END_REFERENCE$/ {phase=1; next}
    !phase {n++; if (NF!=9) bad=1; for (i=1;i<=NF;i++) ref[n,i]=$i; next}
    {m++; if (NF!=9) bad=1; for (i=1;i<=NF;i++) {
      delta=$i-ref[m,i]; scale=1+sqrt(ref[m,i]^2)
      if (sqrt(delta^2)>1e-9*scale) {print "field mismatch at row",m,"column",i; bad=1}
    }}
    END {exit (bad || n!=6 || m!=6)}
  ' || exit 1
}
for ends in "inlet outlet" "outlet inlet"; do
  # Boundary flow is positive into the domain, independently of element order.
  set -- ${ends}
  checkhem "$1" "$2" "T=400 mdot=0.3"
  checkhem "$1" "$2" "rho=753.632 v=4.43" 15.51e6
  checkhem "$1" "$2" "T=400 mdot=0.3" 1e6 "f=0.02 q=2e6"
  checkhem "$1" "$2" "T=400 mdot=0.3" 1e6 "f=0.02 q_wall=1000"
done
checkhem inlet outlet "T=300 v=3" 3e6
checkhem inlet outlet "T=500 mdot=0.3" 3e6
checkhem inlet outlet "T=400 mdot=0.3" 1e6 "f=0.02" "T_guess(x,y,z)=300"
checkhem inlet outlet "T=400 mdot=0.3" 1e6 "f=0.02" "p_guess(x,y,z)=2e6"

rejecthem() {
  expected=$1
  shift
  if diagnostic=$(${feenox} ${dir}/thermal-hydraulics-hem.fee "$@" 2>&1); then
    echo "expected HEM rejection: $*"
    exit 1
  fi
  printf '%s\n' "${diagnostic}" | grep -q "${expected}" || { echo "${diagnostic}"; exit 1; }
}
rejecthem "expects HEM" "TWO_PHASE_MODEL"
rejecthem "expects HEM" "TWO_PHASE_MODEL invalid"
rejecthem "selected once" "TWO_PHASE_MODEL HEM TWO_PHASE_MODEL HEM"
for properties in "f=0" "f=-1" "roughness=0" "f=0.02 T_wall=400" "f=0.02 h_wall=1"; do
  rejecthem "positive explicit Darcy factor" "TWO_PHASE_MODEL HEM" inlet outlet "T=400 mdot=0.3" 1e6 "${properties}"
done
for declaration in "end_time=1" "JUNCTION POINT inlet" \
                   "PUMP POINT inlet HEAD 1 DIRECTION 1 0 0" \
                   "HEAT_STRUCTURE PIPE pipe FUEL fuel"; do
  rejecthem "steady plain pipes" "TWO_PHASE_MODEL HEM" inlet outlet "T=400 mdot=0.3" 1e6 "f=0.02" "${declaration}"
done
rejecthem "without junction or stagnation" "TWO_PHASE_MODEL HEM" inlet outlet "p0=1.005e6 T0=400"
rejecthem "subcooled liquid" "TWO_PHASE_MODEL HEM" inlet outlet "T=700 mdot=0.3"
rejecthem "subcooled liquid" "TWO_PHASE_MODEL HEM" inlet outlet "rho=1 v=1"
rejecthem "saturation needs finite pressure" "TWO_PHASE_MODEL HEM" inlet outlet "T=400 mdot=0.3" 30e6
rejecthem "saturation needs finite pressure" "TWO_PHASE_MODEL HEM" inlet outlet "T=400 mdot=0.3" 1e6 "f=0.02" "p_guess(x,y,z)=1"
rejecthem "branching nodes" "TWO_PHASE_MODEL HEM" in1 out "T=400 mdot=0.3" 1e6 "f=0.02" "MATERIAL branch A=8.78882e-5" thermal-hydraulics-tee.msh
rejecthem "requires TWO_PHASE_MODEL HEM" "DIM 3" inlet outlet "h=4e5 mdot=0.3"
for thermal in "T=400" "rho=900"; do
  rejecthem "'h' conflicts" "TWO_PHASE_MODEL HEM" inlet outlet "h=4e5 ${thermal} mdot=0.3"
done
rejecthem "conflict" "TWO_PHASE_MODEL HEM" inlet outlet "h=4e5 p0=1e6 T0=400"
rejecthem "requires both" "TWO_PHASE_MODEL HEM" inlet outlet "h=4e5 T0=400"
rejecthem "enthalpy" "TWO_PHASE_MODEL HEM" inlet outlet "h=1e8 mdot=0.3"
rejecthem "enthalpy" "TWO_PHASE_MODEL HEM" inlet outlet "h=4e5 mdot=0.3" 1e6 "f=0.02" "h_guess(x,y,z)=1e8"
rejecthem "cannot be combined" "TWO_PHASE_MODEL HEM" inlet outlet "h=4e5 mdot=0.3" 1e6 "f=0.02" "h_guess(x,y,z)=4e5" relap7-pipe.msh "T_guess(x,y,z)=300"
rejecthem "h_guess requires HEM" "DIM 3" inlet outlet "T=400 mdot=0.3" 1e6 "f=0.02" "h_guess(x,y,z)=4e5"
# This requested flow needs pressure above the HEM domain. A full Newton step
# must fail through SNES domain handling, not a fatal property callback error.
rejecthem "DIVERGED_LINE_SEARCH\|DIVERGED_FUNCTION_DOMAIN" "TWO_PHASE_MODEL HEM" inlet outlet "T=400 mdot=30" 15.51e6 "f=0.02" "unused=0" relap7-pipe.msh --snes_linesearch_type=basic
answerzero thermal-hydraulics-hem-fields.fee 1e-12
exitifwrong $?
for field in p T h rho mdot v quality void_fraction; do
  grep -q "Name=\"${field}\"" thermal-hydraulics-hem-fields.vtu || exit 1
done
rm -f thermal-hydraulics-hem-fields.vtu

for ends in "inlet outlet 1" "outlet inlet (0-1)"; do
  set -- ${ends}
  checkbaseline thermal-hydraulics-hem-heated.fee 1e-7 "$1" "$2" "$3" 4e5 1.3e7
  checkbaseline thermal-hydraulics-hem-heated.fee 1e-7 "$1" "$2" "$3" 3e6 "(0-1.3e7)" 0 "mdot=0.1" 1 0
  checkbaseline thermal-hydraulics-hem-heated.fee 1e-7 "$1" "$2" "$3" 4e5 0 325000
  checkbaseline thermal-hydraulics-hem-heated.fee 1e-7 "$1" "$2" "$3" 3e6 0 "(0-325000)" "mdot=0.1" 1 0
  checkbaseline thermal-hydraulics-hem-heated.fee 1e-7 "$1" "$2" "$3" 4e5 6.5e6 162500
  for stream in "4e5 0" "3e6 1"; do
    set -- ${ends} ${stream}
    checkbaseline thermal-hydraulics-hem-heated.fee 1e-7 "$1" "$2" "$3" "$4" 0 0 "mdot=0.1" "$5" "$5"
  done
  set -- ${ends}
  position=0
  if [ "$1" = outlet ]; then position=2; fi
  heated=$(${feenox} ${dir}/thermal-hydraulics-hem-velocity.fee "$1" "$2" "${position}") || exit $?
  pressure=$(printf '%s\n' "${heated}" | awk '{print $1}')
  reference=$(${feenox} ${dir}/thermal-hydraulics-hem.fee "TWO_PHASE_MODEL HEM" inlet outlet "h=1.5e6 mdot=0.0001" "${pressure}" "f=1e-12" "h_guess(x,y,z)=1.6e6") || exit $?
  stream_density=$(printf '%s\n' "${reference}" | awk 'NR==1 {print $7}')
  printf '%s\n' "${heated}" | awk -v rho="${stream_density}" '
    {if (NF!=4 || sqrt(($2/(rho*0.01)-1)^2)>1e-8 || $4>1e-7 ||
         sqrt(($3/rho-1)^2)<1e-3) exit 1}
  ' || { echo "HEM velocity/stream-density or outgoing-enthalpy error: ${heated}"; exit 1; }
done

for ends in "outlet inlet 1" "inlet outlet (0-1)"; do
  set -- ${ends}
  pressure_inlet=$(${feenox} ${dir}/thermal-hydraulics-hem.fee "TWO_PHASE_MODEL HEM" "$1" "$2" \
    "h=1.5e6 mdot=(0-0.1)" 1e6 "f=0.02" "unused=0" relap7-pipe.msh "BC $2 h=4e5") || exit $?
  direction=1
  if [ "$1" = inlet ]; then direction=-1; fi
  printf '%s\n' "${pressure_inlet}" | awk -v sign="${direction}" '
    {if (NF!=9 || sqrt(($6/4e5-1)^2)>1e-8 || sqrt(($8/(sign*0.1)-1)^2)>1e-8) bad=1; n++}
    END {exit (bad || n!=6)}
  ' || { echo "HEM pressure-inlet enthalpy error: ${pressure_inlet}"; exit 1; }
done

for source in 2e6 -2e6 0; do
  checkbaseline thermal-hydraulics-conservation.fee 1e-7 inlet outlet 1 "${source}"
  checkbaseline thermal-hydraulics-conservation.fee 1e-7 outlet inlet "(0-1)" "${source}"
done
for source in 1e6 -1e6; do
  answerzero1 thermal-hydraulics-inventory.fee "${source}" 1e-7
  exitifwrong $?
done

for flux in 10000 -10000 0; do
  answerzero1 thermal-hydraulics-wall-flux.fee ${flux} 1e-7
  exitifwrong $?
done
for perimeter in 0 2; do
  answerzero2 thermal-hydraulics-wall-flux.fee 10000 ${perimeter} 1e-7
  exitifwrong $?
done
for temperature in 565 550; do
  answerzero1 thermal-hydraulics-wall-temperature.fee ${temperature} 1e-7
  exitifwrong $?
done
answerzero2 thermal-hydraulics-wall-temperature.fee 565 0 1e-7
exitifwrong $?
answerzero thermal-hydraulics-wall-transient.fee 1e-7
exitifwrong $?
answerzero thermal-hydraulics-wall-groups.fee 1e-7
exitifwrong $?
answerzero thermal-hydraulics-wall-distributions.fee 1e-7
exitifwrong $?
for flux in 10000 -10000; do
  answerzero1 thermal-hydraulics-wall-reverse.fee ${flux} 1e-7
  exitifwrong $?
done

for properties in "T_wall=565 q_wall=0" "h_wall=1000" "T_wall=565 h_wall=-1" "q_wall=1000 P_h=-1" "T_wall=700"; do
  echo "Rejecting invalid wall properties: ${properties}"
  if ${feenox} ${dir}/thermal-hydraulics-wall-invalid.fee "${properties}"; then
    echo "expected an error"
    exit 1
  fi
done
