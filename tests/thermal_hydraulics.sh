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
