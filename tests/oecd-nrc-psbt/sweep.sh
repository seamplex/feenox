#!/bin/sh
set -eu
. "$(dirname "$0")/functions.sh"
if [ "$#" -lt 2 ] || [ "$#" -gt 3 ] || [ ! -d "$2" ]; then
  echo "usage: sh $0 <feenox> <existing-output-directory> [coarse-cells=512]" >&2
  exit 1
fi
output_dir=$(CDPATH= cd -- "$2" && pwd)
coarse=${3:-512}
case "${coarse}" in
  ''|*[!0-9]*) echo "coarse-cells must be an integer >= 2" >&2; exit 1;;
esac
if [ "${coarse}" -lt 2 ]; then
  echo "coarse-cells must be an integer >= 2" >&2
  exit 1
fi
fine=$((2*coarse))
export OPENBLAS_NUM_THREADS=${OPENBLAS_NUM_THREADS:-1}
export OMP_NUM_THREADS=${OMP_NUM_THREADS:-1}

awk '
  function numeric(x) {return x ~ /^[+-]?([0-9]+[.]?[0-9]*|[.][0-9]+)([eE][+-]?[0-9]+)?$/}
  function invalid() {print "invalid PSBT source row: " FILENAME ":" FNR > "/dev/stderr"; bad=1}
  /^#/ || NF==0 {next}
  FILENAME==ARGV[1] {
    if(NF!=4 || $1 !~ /^[1-4]$/ || $1 in geometry) invalid()
    for(i=1;i<=4;i++) if(!numeric($i) || $i<=0) invalid()
    geometry[$1]=$2 " " $3 " " $4
    next
  }
  FILENAME==ARGV[2] {
    if(NF!=5 || $1 !~ /^[1-4][.][0-9][0-9][0-9][0-9]$/ || $1 in conditions) invalid()
    for(i=2;i<=5;i++) if(!numeric($i) || $i<=0) invalid()
    id[++n]=$1; conditions[$1]=$2 " " $3 " " $4 " " $5
    counts[substr($1,1,1)]++
    next
  }
  {
    if(NF!=3 || !($1 in conditions) || $1 in reference ||
       !numeric($2) || !numeric($3) || $2<0 || $2>1 || $3>1) invalid()
    reference[$1]=$2 " " $3
    references[substr($1,1,1)]++
  }
  END {
    if(counts[1]!=43 || counts[2]!=43 || counts[3]!=20 || counts[4]!=20 ||
       references[1]!=16 || references[2]!=12 || references[3]!=8 || references[4]!=7) {
      print "incomplete PSBT input/reference tables" > "/dev/stderr"; bad=1
    }
    for(s=1;s<=4;s++) if(!(s in geometry)) {
      print "missing PSBT geometry S" s > "/dev/stderr"; bad=1
    }
    if(bad) exit 1
    print "# run pressure_kgf_cm2 G_1e6_kg_m2_h power_kW T_in_C area_mm2 P_w_mm P_h_mm measured_void recalculated_void"
    for(i=1;i<=n;i++) {
      run=id[i]; s=substr(run,1,1)
      print run,conditions[run],geometry[s],((run in reference) ? reference[run] : "NA NA")
    }
  }
' "${benchmark_dir}/geometry.dat" "${benchmark_dir}/cases.dat" \
  "${benchmark_dir}/void-reference.dat" > "${output_dir}/inputs.dat"

mesh=$(mktemp "${TMPDIR:-/tmp}/feenox-psbt-sweep-XXXXXX.msh")
selection=$(mktemp "${TMPDIR:-/tmp}/feenox-psbt-selection-XXXXXX.dat")
trap 'rm -f "${mesh}" "${selection}"' EXIT
trap 'exit 1' HUP INT TERM
printf '# run N status p_in_Pa p_out_Pa h_in_J_kg h_out_J_kg rho_kg_m3 quality void mass_error energy_error momentum_error\n' \
  > "${output_dir}/runs.dat"
for cells in "${coarse}" "${fine}" "$((4*coarse))" "$((8*coarse))"; do
  inputs="${output_dir}/inputs.dat"
  if [ "${cells}" -gt "${fine}" ]; then
    awk -v coarse="${coarse}" -v fine="${fine}" -v mode=refine \
      -f "${benchmark_dir}/sweep-summary.awk" "${output_dir}/inputs.dat" \
      "${output_dir}/runs.dat" > "${selection}"
    if [ ! -s "${selection}" ]; then break; fi
    inputs="${selection}"
  fi
  echo "Sweeping PSBT S1--S4 at N=${cells}" >&2
  gmsh -v 0 -1 -setnumber N "${cells}" "${benchmark_dir}/channel.geo" -o "${mesh}"
  while read -r run pressure flux power temperature area wetted heated measured recalculated; do
    case "${run}" in ''|\#*) continue;; esac
    raw="${output_dir}/${run}-${cells}.out"
    log="${output_dir}/${run}-${cells}.err"
    status=ok
    if "${feenox}" "${benchmark_dir}/psbt.fee" "${mesh}" "${cells}" 1 \
      "${pressure}" "${flux}" "${power}" "${temperature}" \
      0.02 'p=pressure' 'mdot=(0-flow)' "${area}" "${wetted}" "${heated}" \
      --snes_rtol=1e-11 --snes_atol=1e-11 --snes_max_it=100 \
      > "${raw}" 2> "${log}"; then
      if ! psbt_validate "${cells}" "${pressure}" < "${raw}" 2>> "${log}"; then
        status=invalid_output
      fi
    else
      status=solver_failed
      if grep -Fq 'IF97 region 3 is not supported' "${log}"; then
        status=unsupported_properties
      fi
    fi
    if [ "${status}" = ok ]; then
      awk -v run="${run}" -v n="${cells}" '
        NR==1 {mass=$2; energy=$3; momentum=$4}
        NR==2 {print run,n,"ok",$2,$3,$4,$5,$6,$7,$8,mass,energy,momentum}
      ' "${raw}" >> "${output_dir}/runs.dat"
    else
      echo "PSBT ${run} N=${cells}: ${status}; see ${log}" >&2
      echo "${run} ${cells} ${status} NA NA NA NA NA NA NA NA NA NA" >> "${output_dir}/runs.dat"
    fi
  done < "${inputs}"
done
awk -v coarse="${coarse}" -v fine="${fine}" -v summary="${output_dir}/summary.dat" \
  -f "${benchmark_dir}/sweep-summary.awk" "${output_dir}/inputs.dat" \
  "${output_dir}/runs.dat" > "${output_dir}/comparison.dat"
