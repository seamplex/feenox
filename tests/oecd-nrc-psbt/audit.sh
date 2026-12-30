#!/bin/sh
set -eu
. "$(dirname "$0")/functions.sh"
if [ "$#" -ne 2 ] || [ ! -d "$2" ]; then
  echo "usage: sh $0 <feenox> <existing-output-directory>" >&2
  exit 1
fi
output_dir=$(CDPATH= cd -- "$2" && pwd)
mesh=$(mktemp "${TMPDIR:-/tmp}/feenox-psbt-audit-XXXXXX.msh")
trap 'rm -f "${mesh}"' EXIT
trap 'exit 1' HUP INT TERM
gmsh -v 0 -1 -setnumber N 512 "${benchmark_dir}/channel.geo" -o "${mesh}"
echo '# scenario p_in_Pa p_out_Pa h_in_J_kg p_measurement_Pa h_measurement_J_kg rho_measurement_kg_m3 quality void'
for scenario in outlet-pressure inlet-pressure low-friction high-friction low-power high-power low-pressure high-pressure; do
  inlet='p=pressure'; outlet='mdot=(0-flow)'
  darcy=0.02; power_scale=1; pressure_scale=1; pressure_column=2
  case "${scenario}" in
    outlet-pressure) inlet='mdot=flow'; outlet='p=pressure'; pressure_column=3;;
    low-friction) darcy=0.01;;
    high-friction) darcy=0.04;;
    low-power) power_scale=0.99;;
    high-power) power_scale=1.01;;
    low-pressure) pressure_scale=0.99;;
    high-pressure) pressure_scale=1.01;;
  esac
  profile="${output_dir}/${scenario}.dat"
  "${feenox}" "${benchmark_dir}/audit.fee" "${mesh}" 512 1 "150.1*${pressure_scale}" \
    10.91 "69.8*${power_scale}" 319.6 "${darcy}" "${inlet}" "${outlet}" > "${profile}"
  pressure=$(awk -v s="${pressure_scale}" 'BEGIN {printf "%.15g",150.1*s}')
  sed -n '1,2p' "${profile}" | psbt_validate 512 "${pressure}" "${pressure_column}"
  awk -v scenario="${scenario}" '
    NR==2 {pin=$2; pout=$3; hin=$4; rho=$6; quality=$7; void=$8}
    NR==3 {print scenario,pin,pout,hin,$1,$2,rho,quality,void}
  ' "${profile}"
done
