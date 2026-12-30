#!/bin/sh
set -eu
. "$(dirname "$0")/functions.sh"
mesh=$(mktemp "${TMPDIR:-/tmp}/feenox-psbt-uncertainty-XXXXXX.msh")
trap 'rm -f "${mesh}"' EXIT
trap 'exit 1' HUP INT TERM

printf '# N p_scale G_scale Q_scale T_shift_K p_in_Pa p_out_Pa h_in_J_kg h_out_J_kg rho_measurement_kg_m3 quality void mass_error energy_error momentum_error\n'
for cells in 512 1024; do
  gmsh -v 0 -1 -setnumber N "${cells}" "${benchmark_dir}/channel.geo" -o "${mesh}"
  for p_scale in 0.99 1 1.01; do
    pressure=$(awk -v s="${p_scale}" 'BEGIN {printf "%.15g",150.1*s}')
    for g_scale in 0.985 1 1.015; do
      for q_scale in 0.99 1 1.01; do
        for t_shift in '(0-1)' 0 1; do
          t_numeric=${t_shift}
          if [ "${t_shift}" = '(0-1)' ]; then t_numeric=-1; fi
          fields=$("${feenox}" "${benchmark_dir}/psbt.fee" "${mesh}" "${cells}" 1 \
            "150.1*${p_scale}" "10.91*${g_scale}" "69.8*${q_scale}" "319.6+${t_shift}")
          printf '%s\n' "${fields}" | psbt_validate "${cells}" "${pressure}"
          printf '%s\n' "${fields}" | awk -v n="${cells}" -v p="${p_scale}" \
            -v g="${g_scale}" -v q="${q_scale}" -v t="${t_numeric}" '
            NR==1 {mass=$2; energy=$3; momentum=$4}
            NR==2 {
              printf "%d %.15g %.15g %.15g %.15g %s %s %s %s %s %s %s %.15g %.15g %.15g\n",
                n,p,g,q,t,$2,$3,$4,$5,$6,$7,$8,mass,energy,momentum
            }'
        done
      done
    done
  done
done
