#!/bin/sh
set -eu
. "$(dirname "$0")/functions.sh"
dir=${benchmark_dir}

checkhempsbt() {
  psbt_p_scale=${2:-1}
  psbt_flow_scale=${3:-1}
  psbt_power_scale=${4:-1}
  psbt_temperature_shift=${5:-0}
  echo "Comparing HEM with PSBT run 1.2223: orientation=$1 p=${psbt_p_scale} G=${psbt_flow_scale} Q=${psbt_power_scale} dT=${psbt_temperature_shift}"
  orientation=$1
  sign=1
  if [ "${orientation}" = 1 ]; then sign="(0-1)"; fi
  psbt_levels=$(
    for cells in ${psbt_cells}; do
      gmsh -v 0 -1 -setnumber N "${cells}" -setnumber Orientation "${orientation}" \
        "${dir}/channel.geo" -o "${psbt_mesh}" || exit $?
      fields=$("${feenox}" "${dir}/psbt.fee" \
        "${psbt_mesh}" "${cells}" "${sign}" "150.1*${psbt_p_scale}" \
        "10.91*${psbt_flow_scale}" "69.8*${psbt_power_scale}" \
        "319.6+${psbt_temperature_shift}") || exit $?
      printf '%s\n' "${fields}" | awk -v n="${cells}" -v pressure_scale="${psbt_p_scale}" '
        function abs(x) {return x<0 ? -x : x}
        function numeric(x) {return x ~ /^[+-]?([0-9]+[.]?[0-9]*|[.][0-9]+)([eE][+-]?[0-9]+)?$/}
        FNR==NR {
          if($1 ~ /^#/) next
          if(NF!=5) bad=1
          for(j=1;j<=NF;j++) if(!numeric($j)) bad=1
          z=$1; measured=$2; recalculated=$3; reported_quality=$4; recalculated_quality=$5
          if(!(z>0 && z<1.555 && measured>0 && measured<1 &&
               recalculated>0 && recalculated<1)) bad=1
          references++
          next
        }
        {
          row++
          for(j=1;j<=NF;j++) if(!numeric($j)) bad=1
          if(row==1) {
            if(NF!=5 || $1!=n || $5!=0) bad=1
            for(j=2;j<=4;j++) if($j<0 || $j>1e-7) bad=1
          } else if(row==2) {
            if(NF!=8 || abs($1-z)>1e-12 || $2<=$3 ||
               abs($2-150.1*98066.5*pressure_scale)>1e-6 || $4>=$5 || $6<=0 ||
               !($7>0 && $7<1 && $8>0 && $8<1)) bad=1
            outlet_pressure=$3; quality=$7; void=$8
          } else bad=1
        }
        END {
          if(bad || references!=1 || row!=2) {
            print "invalid PSBT reference/output at N=" n > "/dev/stderr"; exit 1
          }
          # Experimental differences are reported, not used as numerical tolerances.
          printf "%d %.15g %.15g %.15g %.15g %.15g %.15g %.15g\n",
            n,void,quality,outlet_pressure,void-measured,void-recalculated,
            quality-reported_quality,quality-recalculated_quality
        }
      ' "${dir}/measured.dat" - || exit $?
    done
  ) || exit $?
  echo "N alpha_HEM quality_HEM p_out[Pa] delta_alpha_measured delta_alpha_recalculated delta_quality_reported delta_quality_recalculated"
  printf '%s\n' "${psbt_levels}"
  printf '%s\n' "${psbt_levels}" | awk -v start="${psbt_first_cells}" '
    function abs(x) {return x<0 ? -x : x}
    {
      if(NF!=8 || $1!=start*2^(NR-1)) bad=1
      if(NR>1) {
        correction=abs($2-previous)
        if(correction<=0) bad=1
        if(NR>2 && (correction/last<0.35 || correction/last>0.8)) bad=1
        last=correction
      }
      previous=$2
    }
    END {exit(bad || NR!=4 || correction>0.001)}
  ' || { echo "HEM PSBT void mesh-refinement failure: ${psbt_levels}"; exit 1; }
}
psbt_mesh=$(mktemp "${TMPDIR:-/tmp}/feenox-hem-psbt-XXXXXX.msh") || exit $?
trap 'rm -f "${psbt_mesh}"' EXIT
trap 'exit 1' HUP INT TERM
psbt_cells="64 128 256 512"
psbt_first_cells=64
for orientation in 0 1; do
  checkhempsbt "${orientation}"
  if [ "${orientation}" = 0 ]; then
    psbt_reference=${psbt_levels}
  else
    printf '%s\nEND_REFERENCE\n%s\n' "${psbt_reference}" "${psbt_levels}" | awk '
      function abs(x) {return x<0 ? -x : x}
      /^END_REFERENCE$/ {phase=1; next}
      !phase {n++; for(i=1;i<=NF;i++) reference[n,i]=$i; next}
      {
        m++
        if(NF!=8) bad=1
        for(i=1;i<=NF;i++)
          if(abs($i-reference[m,i])>1e-10*(1+abs(reference[m,i]))) bad=1
      }
      END {exit(bad || n!=4 || m!=4)}
    ' || { echo "HEM PSBT element-orientation mismatch"; exit 1; }
  fi
done
psbt_cells="128 256 512 1024"
psbt_first_cells=128
for perturbations in "1.01 1.015 0.99 (0-1)" "0.99 0.985 1.01 1"; do
  set -- ${perturbations}
  checkhempsbt 0 "$@"
done
echo "Checking absolute PSBT inputs and S2--S4 geometries, including a subcooled case"
gmsh -v 0 -1 -setnumber N 64 "${dir}/channel.geo" -o "${psbt_mesh}"
psbt_geometry_cases=$(awk '
  FNR==NR {
    if($1 !~ /^#/ && NF) geometry[$1]=$2 " " $3 " " $4
    next
  }
  $1=="2.2241" || $1=="3.6432" || $1=="4.4456" {
    checks++
    print $0,geometry[substr($1,1,1)]
  }
  END {
    if(checks!=3) {
      print "missing PSBT geometry regression cases" > "/dev/stderr"; exit 1
    }
  }
' "${dir}/geometry.dat" "${dir}/cases.dat")
printf '%s\n' "${psbt_geometry_cases}" |
while read -r run pressure flux power temperature area wetted heated; do
  fields=$("${feenox}" "${dir}/psbt.fee" "${psbt_mesh}" 64 1 \
    "${pressure}+0" "${flux}+0" "${power}+0" "${temperature}+0" \
    0.02 'p=pressure' 'mdot=(0-flow)' "${area}+0" "${wetted}+0" "${heated}+0" \
    --snes_rtol=1e-11 --snes_atol=1e-11)
  printf '%s\n' "${fields}" | psbt_validate 64 "${pressure}"
  printf '%s\n' "${fields}" | awk -v run="${run}" -v g="${flux}" -v a="${area}" -v q="${power}" '
    function abs(x) {return x<0 ? -x : x}
    BEGIN {
      # Independent IAPWS97 inlet enthalpies from iapws 1.5.4, in J/kg.
      inlet_h["2.2241"]=1362159.2267695
      inlet_h["3.6432"]=962321.546607067
      inlet_h["4.4456"]=1282463.03550954
    }
    NR==2 {
      if(abs($4-inlet_h[run])>1e-5) {
        print "independent inlet enthalpy mismatch: " run > "/dev/stderr"; exit 1
      }
      if(abs(g*1e6/3600*a*1e-6*($5-$4)/(q*1000)-1)>1e-7) {
        print "published-input energy balance failure: " run > "/dev/stderr"; exit 1
      }
      if(run=="2.2241" && ($7!=0 || $8!=0)) {
        print "expected a subcooled S2 state" > "/dev/stderr"; exit 1
      }
    }'
done
rm -f "${psbt_mesh}"
trap - EXIT HUP INT TERM

