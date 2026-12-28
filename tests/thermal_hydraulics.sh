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
  reference=$(${feenox} ${dir}/thermal-hydraulics-hem.fee "DIM 3" "$@" --snes_atol=1e-12 --snes_rtol=1e-12 --snes_stol=1e-12) || exit $?
  hem=$(${feenox} ${dir}/thermal-hydraulics-hem.fee "TWO_PHASE_MODEL HEM" "$@" --snes_atol=1e-12 --snes_rtol=1e-12 --snes_stol=1e-12) || exit $?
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

checkhembenchmark() {
  echo "Checking independent HEM heated-channel benchmark: orientation=$1 direction=$2"
  orientation=$1
  reverse=$2
  entering=inlet
  leaving=outlet
  if [ "${reverse}" = 1 ]; then entering=outlet; leaving=inlet; fi
  levels=$(
    for cells in 16 32 64 128; do
      gmsh -v 0 -1 -setnumber N "${cells}" -setnumber Orientation "${orientation}" \
        "${dir}/thermal-hydraulics-hem-heated.geo" -o "${benchmark_mesh}" || exit $?
      fields=$(${feenox} "${dir}/thermal-hydraulics-hem-benchmark.fee" \
        "${benchmark_mesh}" "${entering}" "${leaving}") || exit $?
      printf '%s\n' "${fields}" | awk -v n="${cells}" -v reverse="${reverse}" \
        -v orientation="${orientation}" '
        function abs(x) {return x<0 ? -x : x}
        function numeric(x) {return x ~ /^[+-]?([0-9]+[.]?[0-9]*|[.][0-9]+)([eE][+-]?[0-9]+)?$/}
        {
          if(NF!=8) bad=1
          for(j=1;j<=NF;j++) if(!numeric($j)) bad=1
          s=reverse ? 2-$1 : $1
          i=int(s*n/2+0.5)
          if(i<0 || i>n || seen[i]++ || abs(s-2*i/n)>1e-9 ||
             $2!=0 || $3!=0) bad=1
          p[i]=$4; h[i]=$5; rho[i]=$6; q[i]=$7; count++
          if(abs($8/(0.01*(1-2*reverse)*(1-2*orientation))-1)>1e-7 ||
             abs($4-1e6)>1 || $6<=0 || $7<0 || $7>1) bad=1
        }
        END {
          # Continuum energy balance and an independently tabulated IF97 liquid endpoint.
          slope=2.5e5*0.01/0.01
          onset_reference=(762682.84433541063-4e5)/slope
          dx=2/n
          for(i=0;i<=n;i++) {
            if(!seen[i]) bad=1
            error=abs(h[i]-(4e5+slope*dx*i))
            if(error>maximum) maximum=error
            if(q[i]>0 && q[i]<1) {
              if(!mixture++) first=i
            }
            if(i>0) {
              mean=(rho[i-1]+rho[i])/2
              drop=0.02*dx/0.1*0.01^2/(2*mean*0.01^2)
              drop+=0.01^2/0.01^2*(1/rho[i]-1/rho[i-1])
              momentum+=abs(p[i-1]-p[i]-drop)/1000
            }
          }
          if(count!=n+1 || mixture<2 || q[0]!=0 || !(q[n]>0 && q[n]<1) ||
             abs(0.01*(h[n]-4e5)-5000)/5000>1e-7 || momentum>1e-7 ||
             abs(maximum-slope*dx/2)>0.01) bad=1
          gradient=(q[first+1]-q[first])/dx
          if(!(gradient>0)) bad=1
          if(bad) {print "invalid heated-channel benchmark at N=" n > "/dev/stderr"; exit 1}
          onset=first*dx-q[first]/gradient
          if(!(onset>0 && onset<2)) exit 1
          printf "%d %.15g %.15g\n",n,maximum,abs(onset-onset_reference)
        }
      ' || exit $?
    done
  ) || exit $?
  printf '%s\n' "${levels}"
  printf '%s\n' "${levels}" | awk '
    {
      if(NF!=3 || $1!=16*2^(NR-1) || $2<=0 || $3<=0) bad=1
      if(NR>1 && ($2/enthalpy<0.49 || $2/enthalpy>0.51 ||
                  $3/onset<0.49 || $3/onset>0.51)) bad=1
      enthalpy=$2; onset=$3
    }
    END {exit(bad || NR!=4 || enthalpy>2000 || onset>0.008)}
  ' || { echo "HEM analytic enthalpy/saturation-onset refinement failure: ${levels}"; exit 1; }
}
benchmark_mesh=$(mktemp "${TMPDIR:-/tmp}/feenox-hem-benchmark-XXXXXX.msh") || exit $?
trap 'rm -f "${benchmark_mesh}"' EXIT
trap 'exit 1' HUP INT TERM
for orientation in 0 1; do
  for reverse in 0 1; do checkhembenchmark "${orientation}" "${reverse}"; done
done
rm -f "${benchmark_mesh}"
trap - EXIT HUP INT TERM

checkhemmomentumbenchmark() {
  echo "Checking independent HEM momentum benchmark: orientation=$1 direction=$2 flow=$3"
  orientation=$1
  reverse=$2
  flow=$3
  entering=inlet
  leaving=outlet
  if [ "${reverse}" = 1 ]; then entering=outlet; leaving=inlet; fi
  levels=$(
    for cells in 8 16 32 64; do
      gmsh -v 0 -1 -setnumber N "${cells}" -setnumber Orientation "${orientation}" \
        "${dir}/thermal-hydraulics-hem-heated.geo" -o "${momentum_mesh}" || exit $?
      fields=$(${feenox} "${dir}/thermal-hydraulics-hem-momentum.fee" \
        "${momentum_mesh}" "${entering}" "${leaving}" "${flow}") || exit $?
      printf '%s\n' "${fields}" | awk -v n="${cells}" -v reverse="${reverse}" \
        -v orientation="${orientation}" -v flow="${flow}" '
        function abs(x) {return x<0 ? -x : x}
        function numeric(x) {return x ~ /^[+-]?([0-9]+[.]?[0-9]*|[.][0-9]+)([eE][+-]?[0-9]+)?$/}
        FNR==NR {
          if(NF!=3 || $1!=(NR-1)/32) bad=1
          for(j=1;j<=NF;j++) if(!numeric($j)) bad=1
          reference[NR-1]=flow==5 ? $2 : $3
          references++
          next
        }
        {
          if(NF!=8) bad=1
          for(j=1;j<=NF;j++) if(!numeric($j)) bad=1
          s=reverse ? 2-$1 : $1
          i=int(s*n/2+0.5)
          if(i<0 || i>n || seen[i]++ || abs(s-2*i/n)>1e-9 ||
             $2!=0 || $3!=0) bad=1
          p[i]=$4; rho[i]=$6; count++
          if(abs($8/(flow*(1-2*reverse)*(1-2*orientation))-1)>1e-7 ||
             abs($5/1.5e6-1)>1e-7 || $6<=0 || !($7>0 && $7<1) ||
             $4<8e5 || $4>1e6+1e-6) bad=1
        }
        END {
          dx=2/n
          for(i=0;i<=n;i++) {
            if(!seen[i]) bad=1
            error=abs(p[i]-reference[i*64/n])
            if(error>maximum) maximum=error
            if(i>0) {
              mean=(rho[i-1]+rho[i])/2
              friction=0.02*dx/0.1*flow^2/(2*mean*0.01^2)
              acceleration=flow^2/0.01^2*(1/rho[i]-1/rho[i-1])
              momentum+=abs(p[i-1]-p[i]-friction-acceleration)/1000
              if(p[i]>=p[i-1]) bad=1
            }
          }
          if(references!=65 || count!=n+1 || abs(p[0]-1e6)>1e-6 ||
             momentum>1e-7 || maximum<=0) bad=1
          if(bad) {print "invalid momentum benchmark at N=" n > "/dev/stderr"; exit 1}
          printf "%d %.15g %.15g\n",n,maximum,abs(p[n]-reference[64])
        }
      ' "${dir}/thermal-hydraulics-hem-momentum.dat" - || exit $?
    done
  ) || exit $?
  printf '%s\n' "${levels}"
  printf '%s\n' "${levels}" | awk '
    {
      if(NF!=3 || $1!=8*2^(NR-1) || $2<=0 || $3<=0) bad=1
      if(NR>1 && ($2/profile<0.2 || $2/profile>0.3 ||
                  $3/outlet<0.2 || $3/outlet>0.3)) bad=1
      profile=$2; outlet=$3
    }
    END {exit(bad || NR!=4 || profile>0.001 || outlet>0.001)}
  ' || { echo "HEM continuum momentum refinement failure: ${levels}"; exit 1; }
}
momentum_mesh=$(mktemp "${TMPDIR:-/tmp}/feenox-hem-momentum-XXXXXX.msh") || exit $?
trap 'rm -f "${momentum_mesh}"' EXIT
trap 'exit 1' HUP INT TERM
for orientation in 0 1; do
  for reverse in 0 1; do
    for flow in 5 15; do checkhemmomentumbenchmark "${orientation}" "${reverse}" "${flow}"; done
  done
done
rm -f "${momentum_mesh}"
trap - EXIT HUP INT TERM

checkhempsbt() {
  echo "Comparing HEM with PSBT run 1.2223: orientation=$1"
  orientation=$1
  sign=1
  if [ "${orientation}" = 1 ]; then sign="(0-1)"; fi
  psbt_levels=$(
    for cells in 64 128 256 512; do
      gmsh -v 0 -1 -setnumber N "${cells}" -setnumber Orientation "${orientation}" \
        -setnumber PipeLength 1.555 -setnumber Vertical 1 \
        "${dir}/thermal-hydraulics-hem-heated.geo" -o "${psbt_mesh}" || exit $?
      fields=$(${feenox} "${dir}/thermal-hydraulics-hem-psbt.fee" \
        "${psbt_mesh}" "${cells}" "${sign}") || exit $?
      printf '%s\n' "${fields}" | awk -v n="${cells}" '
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
               abs($2-150.1*98066.5)>1e-6 || $4>=$5 || $6<=0 ||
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
      ' "${dir}/thermal-hydraulics-hem-psbt.dat" - || exit $?
    done
  ) || exit $?
  echo "N alpha_HEM quality_HEM p_out[Pa] delta_alpha_measured delta_alpha_recalculated delta_quality_reported delta_quality_recalculated"
  printf '%s\n' "${psbt_levels}"
  printf '%s\n' "${psbt_levels}" | awk '
    function abs(x) {return x<0 ? -x : x}
    {
      if(NF!=8 || $1!=64*2^(NR-1)) bad=1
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
rm -f "${psbt_mesh}"
trap - EXIT HUP INT TERM

checkhempressure() {
  echo "Checking pressure-driven HEM pipe: $*"
  result=$(${feenox} "${dir}/thermal-hydraulics-hem-pressure.fee" "$@") || exit $?
  printf '%s\n' "${result}" | awk -v phase="${expected_phase}" '
    function numeric(x) {return x ~ /^[+-]?([0-9]+[.]?[0-9]*|[.][0-9]+)([eE][+-]?[0-9]+)?$/}
    {for (i=1;i<=NF;i++) if (!numeric($i)) bad=1}
    NR==1 {if (NF!=1 || $1<0 || $1>1e-7) bad=1; next}
    NR==2 {
      if (NF!=3 || !($1>0)) bad=1
      for (i=2;i<=3;i++) {
        if (phase==0 || phase==1) {if ($i!=phase) bad=1}
        else if (!($i>0 && $i<1)) bad=1
      }
    }
    END {exit (bad || NR!=2)}
  ' || { echo "HEM pressure-driven flow/phase error: ${result}"; exit 1; }
  pressure_flow=$(printf '%s\n' "${result}" | awk 'NR==2 {print $1}')
}
pressure_mesh=$(mktemp "${TMPDIR:-/tmp}/feenox-hem-pressure-XXXXXX.msh") || exit $?
trap 'rm -f "${pressure_mesh}"' EXIT
trap 'exit 1' HUP INT TERM
for orientation in 0 1; do
  gmsh -v 0 -1 -setnumber Orientation "${orientation}" "${dir}/thermal-hydraulics-hem-heated.geo" -o "${pressure_mesh}" || exit $?
  sign=1
  if [ "${orientation}" = 1 ]; then sign="(0-1)"; fi
  for ends in "inlet outlet 1" "outlet inlet (0-1)"; do
    for state in "4e5 0 0" "1.5e6 0 2" "3e6 0 1" "4e5 1e6 0" "1.5e6 1e6 2" "1.5e6 (0-1e6) 2" "3e6 (0-1e6) 1"; do
      set -- ${ends} ${state}
      expected_phase=$6
      checkhempressure "$1" "$2" "$3" "$4" "$5" 20 0.02 "${pressure_mesh}" "${sign}"
    done
  done
  expected_phase=2
  checkhempressure inlet outlet 1 1.5e6 0 20 0.02 "${pressure_mesh}" "${sign}"
  base_flow=${pressure_flow}
  # Independent low-dp constant-density limit from the 1 MPa saturation pair.
  awk -v flow="${base_flow}" 'BEGIN {
    x=(1.5e6-762682.84433541063)/(2777119.5376846618-762682.84433541063)
    rho=1/((1-x)/887.12745167477908+x/5.1453858531826837)
    reference=0.01*sqrt(2*rho*0.1*20/(0.02*2))
    error=flow/reference-1
    exit (sqrt(error^2)>1e-4)
  }' || { echo "HEM constant-density flow limit failed: ${base_flow}"; exit 1; }
  checkhempressure inlet outlet 1 1.5e6 0 80 0.02 "${pressure_mesh}" "${sign}"
  awk -v base="${base_flow}" -v flow="${pressure_flow}" 'BEGIN {
    error=flow/(2*base)-1; exit (sqrt(error^2)>1e-3)
  }' || { echo "HEM pressure scaling failed"; exit 1; }
  checkhempressure inlet outlet 1 1.5e6 0 20 0.08 "${pressure_mesh}" "${sign}"
  awk -v base="${base_flow}" -v flow="${pressure_flow}" 'BEGIN {
    error=flow/(0.5*base)-1; exit (sqrt(error^2)>1e-3)
  }' || { echo "HEM friction scaling failed"; exit 1; }
done
rm -f "${pressure_mesh}"
trap - EXIT HUP INT TERM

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
for declaration in "JUNCTION POINT inlet" \
                   "PUMP POINT inlet HEAD 1 DIRECTION 1 0 0" \
                   "HEAT_STRUCTURE PIPE pipe FUEL fuel"; do
  rejecthem "without heat structures or point components" "TWO_PHASE_MODEL HEM" inlet outlet "T=400 mdot=0.3" 1e6 "f=0.02" "${declaration}"
done
rejecthem "without junction or stagnation" "TWO_PHASE_MODEL HEM" inlet outlet "p0=1.005e6 T0=400"
rejecthem "subcooled liquid" "TWO_PHASE_MODEL HEM" inlet outlet "T=700 mdot=0.3"
rejecthem "subcooled liquid" "TWO_PHASE_MODEL HEM" inlet outlet "rho=1 v=1"
rejecthem "saturation needs finite pressure" "TWO_PHASE_MODEL HEM" inlet outlet "T=400 mdot=0.3" 30e6
rejecthem "saturation needs finite pressure" "TWO_PHASE_MODEL HEM" inlet outlet "T=400 mdot=0.3" 1e6 "f=0.02" "p_guess(x,y,z)=1"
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

for ends in "inlet outlet 1" "outlet inlet (0-1)"; do
  set -- ${ends}
  for quality in 0 1e-8 "(1-1e-8)" 1; do
    checkbaseline thermal-hydraulics-hem-saturation.fee 1e-7 "$1" "$2" "$3" "${quality}"
  done
  for quality in 0 1; do
    for offset in 1 "(0-1)"; do
      checkbaseline thermal-hydraulics-hem-saturation.fee 1e-7 "$1" "$2" "$3" "${quality}" "${offset}"
    done
    for source in 1e5 "(0-1e5)"; do
      checkbaseline thermal-hydraulics-hem-saturation.fee 1e-7 "$1" "$2" "$3" "${quality}" 0 "${source}"
    done
  done
done

vertical_mesh=$(mktemp "${TMPDIR:-/tmp}/feenox-hem-vertical-XXXXXX.msh") || exit $?
trap 'rm -f "${vertical_mesh}"' EXIT
trap 'exit 1' HUP INT TERM
gmsh -v 0 -1 -setnumber Vertical 1 "${dir}/thermal-hydraulics-hem-heated.geo" -o "${vertical_mesh}" || exit $?
for ends in "inlet outlet 1" "outlet inlet (0-1)"; do
  set -- ${ends}
  checkbaseline thermal-hydraulics-hem-heated.fee 1e-7 "$1" "$2" "$3" 4e5 1.3e7 0 "mdot=0.1" 0 1 20 "${vertical_mesh}" 1
  checkbaseline thermal-hydraulics-hem-heated.fee 1e-7 "$1" "$2" "$3" 3e6 "(0-1.3e7)" 0 "mdot=0.1" 1 0 20 "${vertical_mesh}" 1
  checkbaseline thermal-hydraulics-hem-heated.fee 1e-7 "$1" "$2" "$3" 4e5 0 0 "mdot=0.1" 0 0 20 "${vertical_mesh}" 1
  checkbaseline thermal-hydraulics-hem-heated.fee 1e-7 "$1" "$2" "$3" 3e6 0 0 "mdot=0.1" 1 1 20 "${vertical_mesh}" 1
done
rm -f "${vertical_mesh}"
trap - EXIT HUP INT TERM

checkhembranching() {
  echo "Checking ideal HEM branching: $*"
  result=$(${feenox} "${dir}/thermal-hydraulics-hem-branching.fee" "$@") || exit $?
  printf '%s\n' "${result}" | awk -v phase="${expected_phase}" '
    function abs(x) {return x<0 ? -x : x}
    function numeric(x) {return x ~ /^[+-]?([0-9]+[.]?[0-9]*|[.][0-9]+)([eE][+-]?[0-9]+)?$/}
    {for (i=1;i<=NF;i++) if (!numeric($i)) bad=1}
    NR==1 {if (NF!=1 || $1<0 || $1>1e-7) bad=1; next}
    NR==2 {
      if (NF!=5 || $1<0 || $1>1 || $2<0 || $2>1 || $5<9.99e5 || $5>1.001e6) bad=1
      if (phase==0 || phase==1) {
        if ($1!=phase || $2!=phase) bad=1
      } else {
        # Independent 1 MPa saturation pair; local tee pressure differs by
        # less than 1 kPa, so its fractions agree within 1e-4.
        x=($4-762682.84433541063)/(2777119.5376846618-762682.84433541063)
        volume=(1-x)/887.12745167477908+x/5.1453858531826837
        alpha=(x/5.1453858531826837)/volume
        if (!($1>0 && $1<1) || abs($1-x)>1e-4 || abs($2-alpha)>1e-4 || abs($3-453.03563239146661)>0.05) bad=1
      }
    }
    END {exit (bad || NR!=2)}
  ' || { echo "HEM branching conservation/phase error: ${result}"; exit 1; }
}
branching_mesh=$(mktemp "${TMPDIR:-/tmp}/feenox-hem-branching-XXXXXX.msh") || exit $?
trap 'rm -f "${branching_mesh}"' EXIT
trap 'exit 1' HUP INT TERM
for orientation in 0 1; do
  gmsh -v 0 -1 -setnumber Orientation "${orientation}" "${dir}/thermal-hydraulics-hem-branching.geo" -o "${branching_mesh}" || exit $?
  sign=1
  if [ "${orientation}" = 1 ]; then sign="(0-1)"; fi
  for streams in "4e5 6e5 0" "4e5 3e6 2" "1.1e6 2.3e6 2" "3e6 3.2e6 1"; do
    set -- ${streams}
    expected_phase=$3
    checkhembranching 0 "$1" "$2" 0 "${branching_mesh}" "${sign}" "${sign}"
  done
  expected_phase=2
  for source in 1e6 "(0-1e6)"; do
    checkhembranching 0 4e5 3e6 "${source}" "${branching_mesh}" "${sign}" "${sign}"
  done
  for stream in "4e5 0" "1.5e6 2" "3e6 1"; do
    set -- ${stream}
    expected_phase=$2
    for source in 0 1e6 "(0-1e6)"; do
      checkhembranching 1 "$1" 3e6 "${source}" "${branching_mesh}" "${sign}" "${sign}" unused=0 \
        "mdot=(0-flow1)" "mdot=(0-flow2)" "h=h1 p=1e6"
    done
  done
done
for declaration in "BC connection h=1.5e6" "MATERIAL connection K=1"; do
  if diagnostic=$(${feenox} "${dir}/thermal-hydraulics-hem-branching.fee" 0 4e5 3e6 0 \
      "${branching_mesh}" "${sign}" "${sign}" "${declaration}" 2>&1); then
    echo "expected rejection of HEM non-ideal connection: ${declaration}"
    exit 1
  fi
  expected="without junction or stagnation"
  printf '%s\n' "${diagnostic}" | grep -q "${expected}" || { echo "${diagnostic}"; exit 1; }
done
rm -f "${branching_mesh}"
trap - EXIT HUP INT TERM

checkhemteeoutput() {
  awk -v change="${expected_change}" -v initial="${initial_phase}" -v final="${final_phase}" \
    -v sample="${tee_sample_interval:-0}" -v endtime="${tee_refinement_end:-0}" '
    function abs(x) {return x<0 ? -x : x}
    function numeric(x) {return x ~ /^[+-]?([0-9]+[.]?[0-9]*|[.][0-9]+)([eE][+-]?[0-9]+)?$/}
    function phase(x,expected) {return expected==2 ? x>0 && x<1 : x==expected}
    {for(i=1;i<=NF;i++) if(!numeric($i)) bad=1}
    NF==8 {
      balances++
      for(i=1;i<=6;i++) if($i<0 || $i>1e-7) bad=1
      if($7<0 || $8<0 || $8>1e-8) bad=1
      next
    }
    NF==7 {
      responses++
      if(!(change*$1>1000) || !($2>1e-4) ||
         !phase($3,initial) || !phase($4,final)) bad=1
      for(i=3;i<=7;i++) if($i<0 || $i>1) bad=1
      if(sample>0 && initial==2 && final==2) for(i=3;i<=7;i++) if(!phase($i,2)) bad=1
      next
    }
    NF==9 && sample>0 {
      if(abs($1-samples*sample)>1e-9) bad=1
      for(i=6;i<=9;i++) if($i<0 || $i>1) bad=1
      samples++
      print
      next
    }
    {bad=1}
    END {
      if(sample>0 && abs((samples-1)*sample-endtime)>1e-9) bad=1
      exit(bad || balances!=1 || responses!=1)
    }
  '
}
checkhemteetransient() {
  echo "Checking transient ideal HEM tee: $*"
  result=$(${feenox} "${dir}/thermal-hydraulics-hem-tee-transient.fee" "$@" \
    --ts_type=beuler --ts_adapt_type=none --ts_max_step_rejections=0) || exit $?
  printf '%s\n' "${result}" | checkhemteeoutput \
    || { echo "HEM tee startup, storage, conservation or phase error: ${result}"; exit 1; }
}
tee_mesh=$(mktemp "${TMPDIR:-/tmp}/feenox-hem-tee-XXXXXX.msh") || exit $?
trap 'rm -f "${tee_mesh}"' EXIT
trap 'exit 1' HUP INT TERM
for orientation in 0 1; do
  gmsh -v 0 -1 -setnumber Orientation "${orientation}" "${dir}/thermal-hydraulics-hem-branching.geo" -o "${tee_mesh}" || exit $?
  sign=1
  if [ "${orientation}" = 1 ]; then sign="(0-1)"; fi
  for mode in 0 1; do
    for perturbation in "2e5 0 1" "(0-2e5) 0 -1" "0 1e7 1" "0 (0-1e7) -1"; do
      set -- ${perturbation}
      expected_change=$3
      initial_phase=2
      final_phase=2
      if [ "${mode}" = 0 ]; then
        checkhemteetransient 0 1.5e6 1.5e6 "$1" "$2" "${tee_mesh}" "${sign}"
      else
        checkhemteetransient 1 1.5e6 1.5e6 "$1" "$2" "${tee_mesh}" "${sign}" unused=0 \
          "mdot=(0-flow1)" "mdot=(0-flow2)" "p=1e6 h=stream(t)"
      fi
    done
  done
  expected_change=1
  initial_phase=2
  final_phase=2
  checkhemteetransient 0 1.1e6 2.3e6 2e5 0 "${tee_mesh}" "${sign}"
  initial_phase=0
  final_phase=0
  checkhemteetransient 0 4e5 6e5 0 1e7 "${tee_mesh}" "${sign}"
  final_phase=2
  checkhemteetransient 0 7.5e5 7.5e5 0 1e7 "${tee_mesh}" "${sign}"
  expected_change=-1
  initial_phase=2
  final_phase=0
  checkhemteetransient 0 8e5 8e5 0 "(0-1e7)" "${tee_mesh}" "${sign}"
  initial_phase=1
  final_phase=1
  checkhemteetransient 0 3e6 3.2e6 0 "(0-1e7)" "${tee_mesh}" "${sign}"
  initial_phase=1
  final_phase=2
  checkhemteetransient 1 2.9e6 2.9e6 "(0-3e5)" 0 "${tee_mesh}" "${sign}" unused=0 \
    "mdot=(0-flow1)" "mdot=(0-flow2)" "p=1e6 h=stream(t)"
  expected_change=1
  initial_phase=2
  final_phase=1
  checkhemteetransient 1 2.6e6 2.6e6 3e5 0 "${tee_mesh}" "${sign}" unused=0 \
    "mdot=(0-flow1)" "mdot=(0-flow2)" "p=1e6 h=stream(t)"
done
for declaration in "BC connection h=1.5e6" "MATERIAL connection K=1"; do
  if diagnostic=$(${feenox} "${dir}/thermal-hydraulics-hem-tee-transient.fee" 0 1.5e6 1.5e6 2e5 0 \
      "${tee_mesh}" "${sign}" "${declaration}" 2>&1); then
    echo "expected rejection of transient HEM non-ideal connection: ${declaration}"
    exit 1
  fi
  printf '%s\n' "${diagnostic}" | grep -q "without junction or stagnation" || { echo "${diagnostic}"; exit 1; }
done
rm -f "${tee_mesh}"
trap - EXIT HUP INT TERM

checkhemteehistories() {
  awk -v axis="${axis}" -v mode="${tee_mode}" -v change="${expected_change}" \
    -v sample="${tee_sample_interval}" -v endtime="${tee_refinement_end}" \
    -v crossing="${tee_phase_crossing}" -v initial="${initial_phase}" -v final="${final_phase}" '
    function abs(x) {return x<0 ? -x : x}
    function phase(q,p) {return p==2 ? q>0 && q<1 : q==p}
    {
      level=$1
      if(NF!=10 || level<1 || level>4 || level!=int(level)) {bad=1; next}
      k=count[level]++
      if(abs($2-sample*k)>1e-9) bad=1
      for(j=3;j<=10;j++) v[level,k,j]=$j
    }
    END {
      samples=int(endtime/sample+0.5)+1
      for(i=1;i<=4;i++) if(count[i]!=samples) bad=1
      if(bad) {print "HEM tee history shape error"; exit 1}
      for(j=3;j<=6;j++) if(j==3 || (mode==0 && j==6) || (mode==1 && (j==4 || j==5))) {
        for(i=1;i<=3;i++) {
          error[i]=0
          for(k=0;k<samples;k++)
            error[i]+=abs(v[i+1,k,j]-v[i,k,j])*(k==0 || k==samples-1 ? 0.5 : 1)
          error[i]/=samples-1
        }
        for(i=1;i<=2;i++) {
          ratio=error[i]==0 ? 0 : error[i+1]/error[i]
          if(ratio<0.35 || ratio>0.8) bad=1
          printf "  enthalpy %d: correction ratio %.6g\n",j-2,ratio
        }
        last_change=abs(v[4,samples-1,j]-v[3,samples-1,j])
        if(error[3]>(axis=="time" ? 1500 : 2500) ||
           last_change>(axis=="time" ? 100 : 1500)) {
          printf "  enthalpy %d: excessive last mean/final correction %.6g %.6g\n",j-2,error[3],last_change
          bad=1
        }
        for(i=1;i<=4;i++) {
          if(change*(v[i,samples-1,j]-v[i,0,j])<=1000) bad=1
          if(crossing) {
            if(!phase(v[i,0,j+4],initial) || !phase(v[i,samples-1,j+4],final)) {
              printf "  phase %d level %d: unexpected initial/final quality %.6g %.6g\n",j-2,i,v[i,0,j+4],v[i,samples-1,j+4]
              bad=1
            }
            for(k=0;k<samples;k++)
              if(!arrival[i,j] && phase(v[i,k,j+4],final)) arrival[i,j]=sample*k
            if(arrival[i,j]<=0.2 || arrival[i,j]>=endtime) bad=1
          }
        }
        if(crossing) {
          printf "  phase %d: finest arrivals %.6g %.6g\n",j-2,arrival[3,j],arrival[4,j]
          if(abs(arrival[4,j]-arrival[3,j])>2*sample+1e-9) bad=1
        }
      }
      if(bad) {print "HEM tee " axis "-refinement failure"; exit 1}
    }
  '
}
checkhemteerefinement() {
  if [ "${tee_mode}" = 0 ]; then
    bc1="h=stream(t) mdot=flow1"
    bc2="h=base2 mdot=flow2"
    bcout="p=1e6"
  else
    bc1="mdot=(0-flow1)"
    bc2="mdot=(0-flow2)"
    bcout="p=1e6 h=stream(t)"
  fi
    for axis in ${tee_refinement_axes}; do
      echo "Checking HEM tee ${axis} refinement: mode=${tee_mode} orientation=${reversed} h=${tee_base} step=${tee_jump} q=${tee_heat}"
      histories=$(
        for level in 1 2 3 4; do
          if [ "${axis}" = time ]; then
            cells=16
            timestep=$(awk -v n="${level}" -v scale="${tee_time_scale}" 'BEGIN {print scale*0.02/2^(n-1)}')
          else
            cells=$(awk -v n="${level}" -v crossing="${tee_phase_crossing}" \
              -v scale="${tee_mesh_scale}" 'BEGIN {print scale*2^(n+1+crossing)}')
            timestep="${tee_mesh_timestep}"
          fi
          gmsh -v 0 -1 -setnumber N "${cells}" -setnumber Orientation "${reversed}" \
            "${dir}/thermal-hydraulics-hem-branching.geo" -o "${tee_mesh}" || exit $?
          result=$(${feenox} "${dir}/thermal-hydraulics-hem-tee-transient.fee" \
            "${tee_mode}" "${tee_base}" "${tee_base}" "${tee_jump}" "${tee_heat}" "${tee_mesh}" \
            "${tee_orientation}" unused=0 "${bc1}" "${bc2}" "${bcout}" \
            "${cells}" "${timestep}" "${tee_refinement_end}" "${tee_sample_interval}" \
            --ts_type=beuler --ts_adapt_type=none --ts_max_step_rejections=0 \
            --snes_linesearch_max_it=10 --snes_max_it=200) || exit $?
          history=$(printf '%s\n' "${result}" | checkhemteeoutput) \
            || { echo "HEM tee-refinement balance or response error: ${result}" >&2; exit 1; }
          printf '%s\n' "${history}" | awk -v level="${level}" '{print level, $0}'
        done
      ) || exit $?
      printf '%s\n' "${histories}" | checkhemteehistories || exit 1
    done
}
tee_mesh=$(mktemp "${TMPDIR:-/tmp}/feenox-hem-tee-refinement-XXXXXX.msh") || exit $?
trap 'rm -f "${tee_mesh}"' EXIT
trap 'exit 1' HUP INT TERM
tee_sample_interval=0.02
tee_refinement_end=0.8
tee_phase_crossing=0
tee_base=1.5e6
tee_time_scale=1
tee_mesh_timestep=0.0025
tee_mesh_scale=1
tee_refinement_axes="time mesh"
initial_phase=2
final_phase=2
for configuration in "0 1 0" "1 (0-1) 1"; do
  set -- ${configuration}
  tee_mode=$1
  tee_orientation=$2
  reversed=$3
  for perturbation in "2e5 0 1" "(0-2e5) 0 -1" "0 1e7 1" "0 (0-1e7) -1"; do
    set -- ${perturbation}
    tee_jump=$1
    tee_heat=$2
    expected_change=$3
    checkhemteerefinement
  done
done
tee_phase_crossing=1
tee_mesh_timestep=0.025
tee_sample_interval=0.2
tee_refinement_end=24
for reversed in 0 1; do
  tee_orientation=1
  if [ "${reversed}" = 1 ]; then tee_orientation="(0-1)"; fi
  for physical in "0 7.5e5 0 1e7 0 2 1" "1 7.6e5 2e5 0 0 2 1" \
                  "1 7.64e5 (0-2e5) 0 2 0 -1"; do
    set -- ${physical}
    tee_mode=$1
    tee_base=$2
    tee_jump=$3
    tee_heat=$4
    initial_phase=$5
    final_phase=$6
    expected_change=$7
    tee_time_scale=10
    tee_mesh_scale=1
    tee_refinement_axes="time mesh"
    if [ "${initial_phase}" = 2 ]; then
      tee_time_scale=5
      tee_mesh_scale=4
    fi
    if [ "${tee_mode}" = 1 ]; then tee_mesh_scale=4; fi
    checkhemteerefinement
  done
done
tee_time_scale=1
tee_mesh_scale=1
tee_mesh_timestep=0.0025
tee_sample_interval=0.02
tee_refinement_end=2
tee_mode=1
tee_heat=0
tee_refinement_axes="time mesh"
for reversed in 0 1; do
  tee_orientation=1
  if [ "${reversed}" = 1 ]; then tee_orientation="(0-1)"; fi
  for physical in "2.6e6 3e5 2 1 1" "2.9e6 (0-3e5) 1 2 -1"; do
    set -- ${physical}
    tee_base=$1
    tee_jump=$2
    initial_phase=$3
    final_phase=$4
    expected_change=$5
    checkhemteerefinement
  done
done
tee_sample_interval=0
rm -f "${tee_mesh}"
trap - EXIT HUP INT TERM

checkhemparallel() {
  echo "Checking pressure-driven HEM split/rejoin: $*"
  reference=$(${feenox} "${dir}/thermal-hydraulics-hem-parallel.fee" "${parallel_mesh}" 1 "$@") || exit $?
  oriented=$(${feenox} "${dir}/thermal-hydraulics-hem-parallel.fee" "${parallel_reversed_mesh}" "(0-1)" "$@") || exit $?
  printf '%s\nEND_REFERENCE\n%s\n' "${reference}" "${oriented}" | awk \
    -v h_in="$2" -v factor="$3" -v q_upper="$4" -v q_lower="$5" '
    function abs(x) {return x<0 ? -x : x}
    function numeric(x) {return x ~ /^[+-]?([0-9]+[.]?[0-9]*|[.][0-9]+)([eE][+-]?[0-9]+)?$/}
    /^END_REFERENCE$/ {phase=1; next}
    {
      if (!phase) n++; else m++
      row=phase ? m : n
      for (i=1;i<=NF;i++) {
        if (!numeric($i)) bad=1
        if (!phase) ref[row,i]=$i
        else if (row>1 && abs($i-ref[row,i])>1e-8*(1+abs(ref[row,i]))) bad=1
      }
      if (row==1) {
        if (NF!=1 || $1<0 || $1>1e-7) bad=1
      } else if (row==2) {
        if (NF!=6 || !($1>0 && $2>0 && $3>0)) bad=1
        if (q_upper==0 && q_lower==0) {
          if (abs($2/$3/sqrt(factor)-1)>1e-4 || abs($4/h_in-1)>1e-8) bad=1
          # Independent constant-density network at 1 MPa for a mixture.
          if (h_in==1.5e6) {
            x=(h_in-762682.84433541063)/(2777119.5376846618-762682.84433541063)
            rho=1/((1-x)/887.12745167477908+x/5.1453858531826837)
            lead=0.02*2/0.1/(2*rho*0.01^2)
            upper=0.02*2*sqrt(2)/0.1/(2*rho*0.01^2)
            lower=upper*factor
            parallel=1/(1/sqrt(upper)+1/sqrt(lower))^2
            expected=sqrt(20/(lead+parallel))
            if (abs($1/expected-1)>1e-4) bad=1
          }
        } else {
          if (abs($5-$6)<100) bad=1
          if (factor==1 && q_upper>q_lower && !($2<$3)) bad=1
          if (factor==1 && q_lower>q_upper && !($3<$2)) bad=1
        }
      } else {
        if (NF!=6 || !($5>0) || $6<0 || $6>1) bad=1
        if (h_in==4e5 && $6!=0 || h_in==3e6 && $6!=1 ||
            h_in==1.5e6 && !($6>0 && $6<1)) bad=1
      }
    }
    END {exit (bad || n!=26 || m!=26)}
  ' || { echo "HEM split/rejoin conservation, distribution or orientation error"; printf '%s\n%s\n' "${reference}" "${oriented}"; exit 1; }
}
parallel_mesh=$(mktemp "${TMPDIR:-/tmp}/feenox-hem-parallel-XXXXXX.msh") || exit $?
parallel_reversed_mesh=$(mktemp "${TMPDIR:-/tmp}/feenox-hem-parallel-reversed-XXXXXX.msh") || { rm -f "${parallel_mesh}"; exit 1; }
trap 'rm -f "${parallel_mesh}" "${parallel_reversed_mesh}"' EXIT
trap 'exit 1' HUP INT TERM
gmsh -v 0 -1 "${dir}/thermal-hydraulics-hem-parallel.geo" -o "${parallel_mesh}" || exit $?
gmsh -v 0 -1 -setnumber Orientation 1 "${dir}/thermal-hydraulics-hem-parallel.geo" -o "${parallel_reversed_mesh}" || exit $?
for ends in "1 inlet outlet" "(0-1) outlet inlet"; do
  for enthalpy in 4e5 1.5e6 3e6; do
    for factor in 1 4; do
      set -- ${ends}
      checkhemparallel "$1" "${enthalpy}" "${factor}" 0 0 "$2" "$3"
    done
  done
  for heating in "1 1e5 0" "1 0 1e5" "4 (0-1e5) 0" "4 1e5 (0-1e5)"; do
    set -- ${ends} ${heating}
    checkhemparallel "$1" 1.5e6 "$4" "$5" "$6" "$2" "$3"
  done
done
checkhemparallel 1 1.5e6 1 0 0 inlet outlet "p_guess(x,y)=1e6"
rm -f "${parallel_mesh}" "${parallel_reversed_mesh}"
trap - EXIT HUP INT TERM

checkhemparalleltransient() {
  echo "Checking transient HEM split/rejoin: ${direction} ${orientation} $*"
  duration=5
  if [ "$1" = 4e5 ]; then duration=20; fi
  transient=$(${feenox} "${dir}/thermal-hydraulics-hem-parallel-transient.fee" "${parallel_mesh}" \
    "${orientation}" "${direction}" "$1" "$2" "$3" "$4" "$5" "$6" "$7" \
    "${entering}" "${leaving}" "${duration}" --ts_type=beuler --ts_adapt_type=none \
    --ts_max_step_rejections=0) || exit $?
  settled=$(${feenox} "${dir}/thermal-hydraulics-hem-parallel.fee" "${parallel_mesh}" "${orientation}" \
    "${direction}" "($1+$5)" "($2+$7)" "$3" "$4" "${entering}" "${leaving}" unused=0 "(2000+$6)") || exit $?
  printf '%s\nEND_TRANSIENT\n%s\n' "${transient}" "${settled}" | awk \
    -v base="$1" -v factor="$2" -v distribution="$8" '
    function abs(x) {return x<0 ? -x : x}
    function numeric(x) {return x ~ /^[+-]?([0-9]+[.]?[0-9]*|[.][0-9]+)([eE][+-]?[0-9]+)?$/}
    /^END_TRANSIENT$/ {steady=1; next}
    {
      for(i=1;i<=NF;i++) if(!numeric($i)) bad=1
      if(steady) {
        row++
        if(row==1 && (NF!=1 || $1<0 || $1>1e-7)) bad=1
        if(row==2) {
          if(NF!=6) bad=1
          for(i=1;i<=6;i++) if(abs($i-final[i])>2e-5*(1+abs($i))) bad=1
        }
        next
      }
      if(NR==1) {
        if(NF!=8) bad=1
        for(i=1;i<=7;i++) if($i<0 || $i>1e-7) bad=1
        if($8<0 || $8>1e-8) bad=1
      }
      if(NR==2) {
        if(NF!=6 || !($1>0 && $2>0 && $3>0)) bad=1
        for(i=1;i<=6;i++) final[i]=$i
      }
      if(NR==3) {
        if(NF!=8 || !($1>0 && $2>0 && $2<1 && $3>0 && $3<1) ||
           $4<0 || !($5>0.01 && $6>1e-3) || $7<0 || !($8>1e-7)) bad=1
        if(abs($2-sqrt(factor)/(1+sqrt(factor)))>1e-3) bad=1
        if(distribution==0 && $7>1e-7) bad=1
        if(distribution!=0 && $4<1e-3) bad=1
        if((distribution==1 || distribution==-1) && distribution*($3-$2)<1e-3) bad=1
        if(base==1.5e6) {
          x=(base-762682.84433541063)/(2777119.5376846618-762682.84433541063)
          rho=1/((1-x)/887.12745167477908+x/5.1453858531826837)
          lead=0.02*2/0.1/(2*rho*0.01^2)
          upper=0.02*2*sqrt(2)/0.1/(2*rho*0.01^2)
          parallel=1/(1/sqrt(upper)+1/sqrt(factor*upper))^2
          if(abs($1/sqrt(2000/(lead+parallel))-1)>0.005) bad=1
        }
      }
    }
    END {exit(bad || NR!=30 || row!=26)}
  ' || { echo "HEM transient split/rejoin balance, inertia, distribution or steady-limit error"; printf '%s\n%s\n' "${transient}" "${settled}"; exit 1; }
}
parallel_mesh=$(mktemp "${TMPDIR:-/tmp}/feenox-hem-parallel-transient-XXXXXX.msh") || exit $?
trap 'rm -f "${parallel_mesh}"' EXIT
trap 'exit 1' HUP INT TERM
for orientation in 1 "(0-1)"; do
  reversed=0
  if [ "${orientation}" = "(0-1)" ]; then reversed=1; fi
  gmsh -v 0 -1 -setnumber Orientation "${reversed}" "${dir}/thermal-hydraulics-hem-parallel.geo" -o "${parallel_mesh}" || exit $?
  for ends in "1 inlet outlet" "(0-1) outlet inlet"; do
    set -- ${ends}
    direction=$1
    entering=$2
    leaving=$3
    checkhemparalleltransient 1.5e6 1 0 0 0 2000 0 0
    checkhemparalleltransient 1.5e6 1 0 0 2e5 0 0 0
    checkhemparalleltransient 1.5e6 4 0 0 "(0-2e5)" 0 0 2
    checkhemparalleltransient 1.5e6 1 1e7 0 0 0 0 -1
    checkhemparalleltransient 1.5e6 1 "(0-1e7)" 0 0 0 0 1
    checkhemparalleltransient 1.5e6 4 1e7 "(0-1e7)" 0 0 0 -1
    checkhemparalleltransient 1.5e6 1 0 0 0 0 3 1
    checkhemparalleltransient 1.5e6 4 0 0 0 0 "(0-3)" -1
    checkhemparalleltransient 4e5 1 0 0 0 2000 0 0
    checkhemparalleltransient 3e6 1 0 0 0 2000 0 0
  done
done
rm -f "${parallel_mesh}"
trap - EXIT HUP INT TERM

checkhemnetworkrefinement() {
  result=$(${feenox} "${dir}/thermal-hydraulics-hem-parallel-transient.fee" "${network_mesh}" \
    "${network_orientation}" "${network_direction}" 1.5e6 1 "${network_heat}" 0 0 0 0 \
    "${entering}" "${leaving}" 1 "$1" "$2" --ts_type=beuler --ts_adapt_type=none \
    --ts_max_step_rejections=0) || exit $?
  printf '%s\n' "${result}" | awk -v change="${expected_change}" '
    function numeric(x) {return x ~ /^[+-]?([0-9]+[.]?[0-9]*|[.][0-9]+)([eE][+-]?[0-9]+)?$/}
    {for(i=1;i<=NF;i++) if(!numeric($i)) bad=1}
    NR==1 {
      if(NF!=8) bad=1
      for(i=1;i<=7;i++) if($i<0 || $i>1e-7) bad=1
      if($8<0 || $8>1e-8) bad=1
    }
    NR==2 {
      if(NF!=6 || !($1>0 && $2>0 && $3>0) || change*($4-1.5e6)<1000) bad=1
      total=$1; upper=$2; lower=$3; mixed_h=$4
    }
    NR==3 {
      if(NF!=8 || !($1>0 && $2>0 && $2<1 && $3>0 && $3<1) ||
         change*(0.5-$3)<0.001 || $4<0.001 || $5<0.01 || $6<1e-3 ||
         $7<0 || $8<1e-4) bad=1
      printf "%.15g %.15g %.15g %.15g %.15g\n",total,upper,lower,mixed_h,$3
    }
    END {exit(bad || NR!=3)}
  ' || { echo "HEM network-refinement balance or transient-response error: ${result}" >&2; exit 1; }
}
network_mesh=$(mktemp "${TMPDIR:-/tmp}/feenox-hem-network-refinement-XXXXXX.msh") || exit $?
trap 'rm -f "${network_mesh}"' EXIT
trap 'exit 1' HUP INT TERM
for configuration in "1 1 0 inlet outlet" "(0-1) (0-1) 1 outlet inlet"; do
  set -- ${configuration}
  network_orientation=$1
  network_direction=$2
  reversed=$3
  entering=$4
  leaving=$5
  for network_heat in 1e7 "(0-1e7)"; do
    expected_change=1
    if [ "${network_heat}" = "(0-1e7)" ]; then expected_change=-1; fi
    for axis in time mesh; do
      echo "Checking HEM network ${axis} refinement: ${configuration} ${network_heat}"
      levels=$(
        for level in 1 2 3 4; do
          if [ "${axis}" = time ]; then
            cells=8
            timestep=$(awk -v level="${level}" 'BEGIN {print 0.04/2^(level-1)}')
          else
            cells=$(awk -v level="${level}" 'BEGIN {print 2^level}')
            timestep=0.005
          fi
          gmsh -v 0 -1 -setnumber N "${cells}" -setnumber Orientation "${reversed}" \
            "${dir}/thermal-hydraulics-hem-parallel.geo" -o "${network_mesh}" || exit $?
          response=$(checkhemnetworkrefinement "${cells}" "${timestep}") || exit $?
          printf '%s %s\n' "${level}" "${response}"
        done
      ) || exit $?
      printf '%s\n' "${levels}"
      printf '%s\n' "${levels}" | awk -v axis="${axis}" '
        function abs(x) {return x<0 ? -x : x}
        {if(NF!=6 || $1!=NR) bad=1; for(j=2;j<=6;j++) v[NR,j]=$j}
        END {
          for(j=2;j<=6;j++) {
            for(i=2;i<=3;i++) {
              coarse=v[i,j]-v[i-1,j]; fine=v[i+1,j]-v[i,j]
              ratio=coarse==0 ? 0 : fine/coarse
              if(ratio<0.35 || ratio>0.7) bad=1
            }
            if(j==5) limit=axis=="time" ? 100 : 250
            else if(j==6) limit=axis=="time" ? 5e-5 : 7e-4
            else limit=axis=="time" ? 0.002 : 0.01
            if(abs(v[4,j]-v[3,j])>limit) bad=1
          }
          if(bad || NR!=4) {print "HEM network " axis "-refinement failure"; exit 1}
        }
      ' || exit 1
    done
  done
done
rm -f "${network_mesh}"
trap - EXIT HUP INT TERM

checkhemphaseoutput() {
  awk -v endtime="${phase_end}" -v sample="${timestep}" '
    function abs(x) {return x<0 ? -x : x}
    function numeric(x) {return x ~ /^[+-]?([0-9]+[.]?[0-9]*|[.][0-9]+)([eE][+-]?[0-9]+)?$/}
    {for(i=1;i<=NF;i++) if(!numeric($i)) bad=1}
    NF==10 {
      if(abs($1-sample*samples)>1e-9) bad=1
      for(i=5;i<=7;i++) if($i<0 || $i>1) bad=1
      samples++
      print
      next
    }
    NF==8 {
      balances++
      if(balances==1) {
        for(i=1;i<=7;i++) if($i<0 || $i>1e-7) bad=1
        if($8<0 || $8>1e-8) bad=1
      } else {
        if(!($1>0 && $3>0 && $3<1) || abs($2-0.5)>1e-7 ||
           $4<0.001 || $5<0.01 || $6<1e-3 || $7<0.001 || $8<1e-4) bad=1
      }
      next
    }
    NF==6 {
      responses++
      for(i=1;i<=3;i++) if($i<=0) bad=1
      next
    }
    {bad=1}
    END {exit(bad || balances!=2 || responses!=1 || abs((samples-1)*sample-endtime)>1e-9)}
  '
}
checkhemphasehistories() {
  awk -v axis="${axis}" -v endtime="${phase_end}" \
    -v initial="${phase_initial}" -v final="${phase_final}" -v change="${expected_change}" '
    function abs(x) {return x<0 ? -x : x}
    function phase(q,p) {return p==2 ? q>0 && q<1 : q==p}
    {
      level=$1
      if(abs($2/0.04-int($2/0.04+0.5))>1e-8) next
      if(NF!=11 || level<1 || level>4 || level!=int(level)) bad=1
      k=count[level]++
      if(abs($2-0.04*k)>1e-9) bad=1
      for(j=3;j<=11;j++) v[level,k,j]=$j
    }
    END {
      samples=int(endtime/0.04+0.5)+1
      for(i=1;i<=4;i++) if(count[i]!=samples) bad=1
      if(bad) {print "HEM phase-front history shape error"; exit 1}
      for(j=3;j<=5;j++) {
        for(i=1;i<=3;i++) {
          error[i]=0
          for(k=0;k<samples;k++)
            error[i]+=abs(v[i+1,k,j]-v[i,k,j])*(k==0 || k==samples-1 ? 0.5 : 1)
          error[i]/=samples-1
        }
        for(i=1;i<=2;i++) {
          ratio=error[i]==0 ? 0 : error[i+1]/error[i]
          if(ratio<0.35 || ratio>0.85) bad=1
          printf "  signal %d: correction ratio %.6g\n",j-2,ratio
        }
        limit=axis=="time" ? 1000 : 2500
        last_limit=axis=="time" ? 500 : 4000
        last_change=abs(v[4,samples-1,j]-v[3,samples-1,j])
        if(error[3]>limit || last_change>last_limit) {
          printf "  signal %d: excessive last mean/final correction %.6g %.6g\n",j-2,error[3],last_change
          bad=1
        }
      }
      for(j=3;j<=5;j++) {
        for(i=1;i<=4;i++) {
          if(!phase(v[i,0,j+3],initial) || !phase(v[i,samples-1,j+3],final) ||
             change*(v[i,samples-1,j]-v[i,0,j])<=1000) {
            printf "  phase %d level %d: unexpected initial/final quality %.6g %.6g\n",j-2,i,v[i,0,j+3],v[i,samples-1,j+3]
            bad=1
          }
          for(k=0;k<samples;k++)
            if(!arrival[i,j] && phase(v[i,k,j+3],final)) arrival[i,j]=0.04*k
          if(arrival[i,j]<=0.2 || arrival[i,j]>=endtime) bad=1
        }
        if(abs(arrival[4,j]-arrival[3,j])>0.12+1e-9) {
          printf "  phase %d: excessive last arrival change %.6g %.6g\n",j-2,arrival[3,j],arrival[4,j]
          bad=1
        }
      }
      if(bad) {print "HEM phase-front " axis "-refinement failure"; exit 1}
    }
  '
}
checkhemflowhistories() {
  awk -v axis="${axis}" -v endtime="${phase_end}" '
    function abs(x) {return x<0 ? -x : x}
    {
      level=$1
      if(level<1 || level>4) next
      if(NF!=11 || $10+$11==0) {bad=1; next}
      k=count[level]++
      time[level,k]=$2
      for(j=1;j<=3;j++) v[level,k,j]=$(j+8)
      v[level,k,4]=$10/($10+$11)
    }
    END {
      for(i=1;i<=4;i++)
        if(count[i]<2 || time[i,0]!=0 || abs(time[i,count[i]-1]-endtime)>1e-9) bad=1
      if(bad) {print "HEM flow-history shape error"; exit 1}
      for(j=1;j<=4;j++) {
        scale=v[1,0,j]
        if(scale<=0) {bad=1; continue}
        for(i=1;i<=3;i++) {
          error[i]=0; peak[i]=0; previous=0
          coarse_dt=time[i,1]
          for(k=0;k<count[i+1];k++) {
            position=time[i+1,k]/coarse_dt
            left=int(position+1e-8)
            if(left>=count[i]-1) coarse=v[i,count[i]-1,j]
            else coarse=v[i,left,j]+(position-left)*(v[i,left+1,j]-v[i,left,j])
            delta=v[i+1,k,j]-coarse
            if(abs(delta)>peak[i]) peak[i]=abs(delta)
            if(k>0) {
              step=time[i+1,k]-time[i+1,k-1]
              # Integrate the absolute difference of the two linear interpolants.
              if(previous*delta<0)
                error[i]+=step*(previous^2+delta^2)/(2*(abs(previous)+abs(delta)))
              else error[i]+=step*(abs(previous)+abs(delta))/2
            }
            previous=delta
          }
          error[i]/=endtime
        }
        for(i=1;i<=2;i++) {
          ratio=error[i]>0 ? error[i+1]/error[i] : 0
          printf "  flow %d: correction ratio %.6g\n",j,ratio
          if(ratio<=0 || ratio>=1 || (i==2 && ratio>0.85)) bad=1
        }
        printf "  flow %d: last relative mean/maximum correction %.6g %.6g\n",j,error[3]/scale,peak[3]/scale
        if(error[3]>0.01*scale || peak[3]>0.05*scale) bad=1
      }
      if(bad) {print "HEM flow-history " axis "-refinement failure"; exit 1}
    }
  '
}
phase_mesh=$(mktemp "${TMPDIR:-/tmp}/feenox-hem-network-phase-XXXXXX.msh") || exit $?
trap 'rm -f "${phase_mesh}"' EXIT
trap 'exit 1' HUP INT TERM
for configuration in "1 1 0 inlet outlet" "(0-1) (0-1) 1 outlet inlet"; do
  set -- ${configuration}
  network_orientation=$1
  network_direction=$2
  reversed=$3
  entering=$4
  leaving=$5
  for physical in "7.6e5 1e7 1 0 2 1" "7.64e5 (0-4e6) 1.2 2 0 -1" \
                  "2.76e6 1e7 1 2 1 1" "2.79e6 (0-1e7) 1 1 2 -1"; do
    set -- ${physical}
    phase_base=$1
    phase_heat=$2
    phase_end=$3
    phase_initial=$4
    phase_final=$5
    expected_change=$6
    for refinement in time mesh flow-time; do
      axis=${refinement}
      initial_timestep=0.04
      if [ "${refinement}" = flow-time ]; then
        [ "${phase_base}" = 7.64e5 ] || continue
        axis=time
        initial_timestep=0.005
      fi
      echo "Checking HEM network phase-front ${refinement} refinement: ${configuration} ${physical}"
      histories=$(
        for level in 1 2 3 4; do
          if [ "${axis}" = time ]; then
            cells=8
            timestep=$(awk -v dt="${initial_timestep}" -v n="${level}" 'BEGIN {print dt/2^(n-1)}')
          else
            cells=$(awk -v n="${level}" 'BEGIN {print 2^n}')
            timestep=0.005
          fi
          gmsh -v 0 -1 -setnumber N "${cells}" -setnumber Orientation "${reversed}" \
            "${dir}/thermal-hydraulics-hem-parallel.geo" -o "${phase_mesh}" || exit $?
          echo "  N=${cells} dt=${timestep}" >&2
          result=$(${feenox} "${dir}/thermal-hydraulics-hem-parallel-transient.fee" \
            "${phase_mesh}" "${network_orientation}" "${network_direction}" "${phase_base}" \
            1 "${phase_heat}" 0 0 0 0 "${entering}" "${leaving}" "${phase_end}" \
            "${cells}" "${timestep}" "${timestep}" --ts_type=beuler --ts_adapt_type=none \
            --ts_max_step_rejections=0 --snes_linesearch_max_it=10 --snes_max_it=200) || exit $?
          history=$(printf '%s\n' "${result}" | checkhemphaseoutput) \
            || { echo "HEM phase-front balance or response error: ${result}" >&2; exit 1; }
          printf '%s\n' "${history}" | awk -v level="${level}" '{print level, $0}'
        done
      ) || exit $?
      printf '%s\n' "${histories}" | checkhemphasehistories || exit 1
      # Coarse condensation time grids remain outside the flow-convergence range.
      if [ "${phase_base}" = 7.6e5 ] || [ "${refinement}" = flow-time ] || \
         { [ "${phase_base}" = 7.64e5 ] && [ "${axis}" = mesh ]; }; then
        printf '%s\n' "${histories}" | checkhemflowhistories || exit 1
      fi
    done
  done
done
rm -f "${phase_mesh}"
trap - EXIT HUP INT TERM

checkhemrefinement() {
  echo "Checking HEM mesh refinement: $*"
  levels=$(
    for cells in 20 40 80 160 320; do
      gmsh -v 0 -1 -setnumber N "${cells}" "${dir}/thermal-hydraulics-hem-heated.geo" -o "${refinement_mesh}" || exit $?
      fields=$(${feenox} "${dir}/thermal-hydraulics-hem-refinement.fee" "$@" \
        0 "mdot=0.1" "${phase_in}" "${phase_out}" "${cells}" "${refinement_mesh}") || exit $?
      printf '%s\n' "${fields}" | awk -v n="${cells}" -v reverse="${reverse}" \
        -v phase_in="${phase_in}" -v phase_out="${phase_out}" -v h_in="$4" '
        function abs(x) {return x<0 ? -x : x}
        function numeric(x) {return x ~ /^[+-]?([0-9]+[.]?[0-9]*|[.][0-9]+)([eE][+-]?[0-9]+)?$/}
        NR==1 {if (NF!=1 || !numeric($1) || $1<0 || $1>1e-7) bad=1; conservation=$1; next}
        {
          if (NF!=7) bad=1
          for (j=1;j<=NF;j++) if (!numeric($j)) bad=1
          s=reverse ? 2-$1 : $1
          i=int(s*n/2+0.5)
          if (i<0 || i>n || seen[i]++) bad=1
          p[i]=$4; quality[i]=$7; count++
          # The continuum profile starts at the entering stream enthalpy.
          rise=phase_in==0 ? 2.6e6 : -2.6e6
          error=abs($5-h_in-rise*s/2)/abs(rise)
          if (error>continuum_error) continuum_error=error
        }
        END {
          for (i=0;i<=n;i++) {
            if (!seen[i] || quality[i]<0 || quality[i]>1) bad=1
            if (i>0 && (quality[i]-quality[i-1])*(phase_out-phase_in)<0) bad=1
            if (quality[i]>0 && quality[i]<1) {
              if (!mixture++) first=i
              last=i
            }
          }
          if (count!=n+1 || mixture<2 || quality[0]!=phase_in || quality[n]!=phase_out) bad=1
          if (bad) {print "invalid refinement fields at N=" n > "/dev/stderr"; exit 1}
          # Extrapolate the two nearest unclipped mixture qualities to each
          # saturation endpoint; using clipped nodes would lock it to the mesh.
          slope_in=(quality[first+1]-quality[first])/(2/n)
          slope_out=(quality[last]-quality[last-1])/(2/n)
          if (slope_in==0 || slope_out==0) {
            print "zero mixture-quality slope at N=" n > "/dev/stderr"; exit 1
          }
          entry=2*first/n+(quality[0]-quality[first])/slope_in
          leave=2*last/n+(quality[n]-quality[last])/slope_out
          if (!(entry>0 && entry<leave && leave<2)) {
            print "invalid phase-transition locations at N=" n > "/dev/stderr"; exit 1
          }
          printf "%d %.15g %.15g %.15g %.15g %.15g\n",n,p[0]-p[n],entry,leave,conservation,continuum_error
        }
      ' || exit $?
    done
  ) || exit $?
  printf '%s\n' "${levels}"
  printf '%s\n' "${levels}" | awk '
    function abs(x) {return x<0 ? -x : x}
    {
      if (NF!=6 || $1!=20*2^(NR-1)) bad=1
      if (abs($6-1/(2*$1))>1e-8) {
        print "continuum enthalpy error differs from the inlet half-cell offset at N=" $1
        bad=1
      }
      for (j=2;j<=4;j++) value[NR,j]=$j
    }
    END {
      if (NR!=5) bad=1
      for (j=2;j<=4;j++) {
        for (i=2;i<=4;i++) {
          coarse=value[i,j]-value[i-1,j]
          fine=value[i+1,j]-value[i,j]
          ratio=coarse==0 ? 0 : fine/coarse
          if (ratio<0.35 || ratio>0.7) {
            print "non-first-order refinement at level",i,"column",j,"ratio",ratio
            bad=1
          }
        }
        correction=abs(value[5,j]-value[4,j])
        limit=j==2 ? 0.01*abs(value[5,j]) : 0.01
        if (correction>limit) {print "finest-grid correction too large in column",j; bad=1}
      }
      exit bad
    }
  ' || exit 1
}
refinement_mesh=$(mktemp "${TMPDIR:-/tmp}/feenox-hem-refinement-XXXXXX.msh") || exit $?
trap 'rm -f "${refinement_mesh}"' EXIT
trap 'exit 1' HUP INT TERM
for ends in "inlet outlet 1" "outlet inlet (0-1)"; do
  set -- ${ends}
  reverse=0
  if [ "$1" = outlet ]; then reverse=1; fi
  phase_in=0
  phase_out=1
  checkhemrefinement "$1" "$2" "$3" 4e5 1.3e7
  phase_in=1
  phase_out=0
  checkhemrefinement "$1" "$2" "$3" 3e6 "(0-1.3e7)"
done
rm -f "${refinement_mesh}"
trap - EXIT HUP INT TERM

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

checkheminventory() {
  echo "Checking sealed transient HEM: $*"
  result=$(${feenox} "${dir}/thermal-hydraulics-hem-inventory.fee" "$@" --options_left=0) || exit $?
  printf '%s\n' "${result}" | awk -v crossing="${crossing}" '
    function numeric(x) {return x ~ /^[+-]?([0-9]+[.]?[0-9]*|[.][0-9]+)([eE][+-]?[0-9]+)?$/}
    {for(i=1;i<=NF;i++) if(!numeric($i)) bad=1}
    NR==1 {if(NF!=1 || $1<0 || $1>2e-6) bad=1; next}
    NR==2 {
      if(NF!=4 || $1<0 || $1>1 || $2<0 || $2>1 || $3<611.213 || $3>16529200 || $4<273.15 || $4>1073.15) bad=1
      if(crossing=="liquid-mixture" && !($1==0 && $2>1e-8 && $2<1)) bad=1
      if(crossing=="mixture-liquid" && !($1>1e-8 && $1<1 && $2==0)) bad=1
      if(crossing=="vapor-mixture" && !($1==1 && $2>0 && $2<1-1e-8)) bad=1
      if(crossing=="mixture-vapor" && !($1>0 && $1<1-1e-8 && $2==1)) bad=1
    }
    END {exit (bad || NR!=2)}
  ' || { echo "HEM inventory or crossing error: ${result}"; exit 1; }
}
crossing=none
for source in 1e6 "(0-1e6)" 0; do
  checkheminventory "${source}" 1.5e6
done
checkheminventory 1e6 4e5 0.2 "T_0(x,y,z)=400" unused=0 "T(0,0,0)-400"
crossing=liquid-mixture
checkheminventory "(0-1e6)" 762681.8443354106
crossing=mixture-liquid
checkheminventory 1e6 762683.04577908
crossing=vapor-mixture
checkheminventory "(0-1e5)" 2777120.537684662
crossing=mixture-vapor
checkheminventory 1e5 2777119.336240993
for invalid in "h_0(x)=1.5e6" "h_0(x,y,z)=1e8" "h_0(x,y,z)=1.5e6"; do
  extra=unused=0
  if [ "${invalid}" = "h_0(x,y,z)=1.5e6" ]; then extra="T_0(x,y,z)=400"; fi
  if diagnostic=$(${feenox} "${dir}/thermal-hydraulics-hem-inventory.fee" 1e6 1.5e6 0.2 "${invalid}" "${extra}" 2>&1); then
    echo "expected invalid HEM initial-state rejection: ${invalid}"; exit 1
  fi
  printf '%s\n' "${diagnostic}" | grep -q "needs 3 arguments\|enthalpy\|cannot be combined" || { echo "${diagnostic}"; exit 1; }
done
rejecthem "h_0 requires HEM" "DIM 3" inlet outlet "T=400 mdot=0.3" 1e6 "f=0.02" "end_time=0.1" relap7-pipe.msh "h_0(x,y,z)=1.5e6"

checkhemflowing() {
  echo "Checking flowing-pipe HEM transient: $*"
  result=$(${feenox} "${dir}/thermal-hydraulics-hem-flowing.fee" "$@" --ts_type=beuler --ts_adapt_type=none) || exit $?
  printf '%s\n' "${result}" | awk -v change="${expected_change}" '
    function numeric(x) {return x ~ /^[+-]?([0-9]+[.]?[0-9]*|[.][0-9]+)([eE][+-]?[0-9]+)?$/}
    {for(i=1;i<=NF;i++) if(!numeric($i)) bad=1}
    NR==1 {if(NF!=3) bad=1; for(i=1;i<=NF;i++) if($i<0 || $i>1e-7) bad=1}
    NR==2 {
      if(NF!=4 || $1<0 || $1>1 || $2<0 || $2>1 || !($4>0)) bad=1
      if(change>0 && !($2-$1>0.05)) bad=1
      if(change<0 && !($1-$2>0.05)) bad=1
      if(change==0 && ($1!=0 || $2!=0)) bad=1
    }
    END {exit(bad || NR!=2)}
  ' || { echo "HEM flowing startup, flux balance or response error: ${result}"; exit 1; }
}
for ends in "inlet outlet 1" "outlet inlet (0-1)"; do
  set -- ${ends}
  expected_change=1
  checkhemflowing "$1" "$2" "$3" 2e5 0
  checkhemflowing "$1" "$2" "$3" 0 1e7
  checkhemflowing "$1" "$2" "$3" 2e5 0 "h_0(x,y,z)=1.5e6"
  expected_change=-1
  checkhemflowing "$1" "$2" "$3" "(0-2e5)" 0
  checkhemflowing "$1" "$2" "$3" 0 "(0-1e7)"
  expected_change=0
  checkhemflowing "$1" "$2" "$3" 1e5 0 unused=0 4e5
done

checkhemtransport() {
  cells=$1
  timestep=$2
  shift 2
  result=$(${feenox} "${dir}/thermal-hydraulics-hem-transport.fee" "$@" 0 unused=0 1.5e6 \
    "${cells}" "${transport_mesh}" "${timestep}" 0.8 --ts_type=beuler --ts_adapt_type=none) || exit $?
  printf '%s\n' "${result}" | awk '
    function numeric(x) {return x ~ /^[+-]?([0-9]+[.]?[0-9]*|[.][0-9]+)([eE][+-]?[0-9]+)?$/}
    {for(i=1;i<=NF;i++) if(!numeric($i)) bad=1}
    NR==1 {if(NF!=3) bad=1; for(i=1;i<=NF;i++) if($i<0 || $i>1e-7) bad=1}
    NR==2 {if(NF!=4 || !($1>0 && $1<1 && $2>0 && $2<1 && $4>0)) bad=1}
    NR==3 {
      if(NF!=6 || !($1>0.2 && $1<$2 && $2<$3 && $3<0.8) ||
         $4<=0 || $5<0.97 || $5>1.002 || $6<0 || $6>1e-4) bad=1
      printf "%.15g %.15g %.15g %.15g\n",$1,$2,$3,$4
    }
    END {if(bad || NR!=3) {print "invalid HEM transport response" > "/dev/stderr"; exit 1}}
  ' || { echo "${result}" >&2; exit 1; }
}
transport_mesh=$(mktemp "${TMPDIR:-/tmp}/feenox-hem-transport-XXXXXX.msh") || exit $?
trap 'rm -f "${transport_mesh}"' EXIT
trap 'exit 1' HUP INT TERM
for ends in "inlet outlet 1" "outlet inlet (0-1)"; do
  for amplitude in 2e3 "(0-2e3)"; do
    set -- ${ends}
    echo "Checking HEM transport refinement: ${ends} ${amplitude}"
    gmsh -v 0 -1 -setnumber N 20 "${dir}/thermal-hydraulics-hem-heated.geo" -o "${transport_mesh}" || exit $?
    levels=$(
      for timestep in 0.02 0.01 0.005 0.0025; do
        arrivals=$(checkhemtransport 20 "${timestep}" "$1" "$2" "$3" "${amplitude}") || exit $?
        printf '%s %s\n' "${timestep}" "${arrivals}"
      done
    ) || exit $?
    printf '%s\n' "${levels}" | awk '
      function abs(x) {return x<0 ? -x : x}
      {if(NF!=5 || abs($1-0.02/2^(NR-1))>1e-12) bad=1; for(j=2;j<=5;j++) v[NR,j]=$j}
      END {
        for(j=2;j<=5;j++) {
          for(i=2;i<=3;i++) {
            coarse=v[i,j]-v[i-1,j]; fine=v[i+1,j]-v[i,j]
            ratio=coarse==0 ? 0 : fine/coarse
            if(ratio<0.35 || ratio>0.7) bad=1
          }
          limit=j==3 ? 0.002 : 0.015
          if(abs(v[4,j]-v[3,j])>limit) bad=1
        }
        if(bad || NR!=4) {print "HEM transport time-refinement failure"; exit 1}
      }
    ' || exit 1
    levels=$(
      for cells in 5 10 20 40; do
        gmsh -v 0 -1 -setnumber N "${cells}" "${dir}/thermal-hydraulics-hem-heated.geo" -o "${transport_mesh}" || exit $?
        arrivals=$(checkhemtransport "${cells}" 0.0025 "$1" "$2" "$3" "${amplitude}") || exit $?
        printf '%s %s\n' "${cells}" "${arrivals}"
      done
    ) || exit $?
    printf '%s\n' "${levels}"
    printf '%s\n' "${levels}" | awk '
      function abs(x) {return x<0 ? -x : x}
      {if(NF!=5 || $1!=5*2^(NR-1)) bad=1; for(j=2;j<=5;j++) v[NR,j]=$j}
      END {
        for(j=2;j<=5;j++) {
          for(i=2;i<=3;i++) {
            coarse=v[i,j]-v[i-1,j]; fine=v[i+1,j]-v[i,j]
            ratio=coarse==0 ? 0 : fine/coarse
            lower=j==3 ? 0.35 : 0.6; upper=j==3 ? 0.7 : 0.9
            if(ratio<lower || ratio>upper) bad=1
          }
        }
        if(!(v[4,5]<v[3,5] && v[3,5]<v[2,5] && v[2,5]<v[1,5]) ||
           v[4,5]>0.15 || abs(v[4,3]-v[3,3])>0.003) bad=1
        x=(1.5e6-762682.84433541063)/(2777119.5376846618-762682.84433541063)
        rho=1/((1-x)/887.12745167477908+x/5.1453858531826837)
        residence=0.2+rho*0.001*2/0.1
        if(abs(v[4,3]-residence)>0.005) bad=1
        if(bad || NR!=4) {print "HEM transport mesh-refinement or residence-limit failure"; exit 1}
      }
    ' || exit 1
  done
done
rm -f "${transport_mesh}"
trap - EXIT HUP INT TERM

checkhemphasefront() {
  cells=$1
  timestep=$2
  shift 2
  result=$(${feenox} "${dir}/thermal-hydraulics-hem-phase-front.fee" "$@" 0 unused=0 "${phase_base}" \
    "${cells}" "${phase_mesh}" "${timestep}" 0.8 "${phase_length}" "${phase_saturation}" \
    --ts_type=beuler --ts_adapt_type=none --ts_max_step_rejections=0) || exit $?
  printf '%s\n' "${result}" | awk -v base="${phase_base}" -v sat="${phase_saturation}" '
    function numeric(x) {return x ~ /^[+-]?([0-9]+[.]?[0-9]*|[.][0-9]+)([eE][+-]?[0-9]+)?$/}
    {for(i=1;i<=NF;i++) if(!numeric($i)) bad=1}
    NR==1 {if(NF!=3) bad=1; for(i=1;i<=NF;i++) if($i<0 || $i>1e-7) bad=1}
    NR==2 {
      if(NF!=4 || $1<0 || $1>1 || $2<0 || $2>1 || !($4>0) ||
         !((base-sat)*($3-sat)<0)) bad=1
      if(sat<1e6) {
        if(base<sat && !($1==0 && $2>0 && $2<1)) bad=1
        if(base>sat && !($1>0 && $1<1 && $2==0)) bad=1
      } else {
        if(base<sat && !($1>0 && $1<1 && $2==1)) bad=1
        if(base>sat && !($1==1 && $2>0 && $2<1)) bad=1
      }
    }
    NR==3 {
      if(NF!=6 || !($1>0.2 && $1<$2 && $2<$3 && $3<0.8) ||
         $4<=0 || $5<0.97 || $5>1.002 || $6<0 || $6>2e-4) bad=1
      t10=$1; t50=$2; t90=$3; width=$4
    }
    NR==4 {
      if(NF!=3 || !($1>0.2 && $1<0.8 && $2>0 && $2<1) || $3<0 || $3>1e-8) bad=1
      if(($2<0.1 && !($1<t10)) || ($2>0.1 && $2<0.5 && !($1>t10 && $1<t50)) ||
         ($2>0.5 && $2<0.9 && !($1>t50 && $1<t90)) || ($2>0.9 && !($1>t90))) bad=1
      printf "%.15g %.15g %.15g %.15g %.15g\n",t10,t50,t90,width,$1
    }
    END {if(bad || NR!=4) {print "invalid HEM phase-front response" > "/dev/stderr"; exit 1}}
  ' || { echo "${result}" >&2; exit 1; }
}
phase_mesh=$(mktemp "${TMPDIR:-/tmp}/feenox-hem-phase-XXXXXX.msh") || exit $?
trap 'rm -f "${phase_mesh}"' EXIT
trap 'exit 1' HUP INT TERM
for ends in "inlet outlet 1" "outlet inlet (0-1)"; do
  for state in "2.6e6 3e5" "2.9e6 (0-3e5)" "7.5e5 2e5" "9.5e5 (0-2e5)"; do
    set -- ${state}
    phase_base=$1
    phase_amplitude=$2
    case "${phase_base}" in
      7.5e5|9.5e5) phase_saturation=762682.84433541063; phase_length=0.02 ;;
      *) phase_saturation=2777119.5376846618; phase_length=2 ;;
    esac
    set -- ${ends}
    echo "Checking large-amplitude HEM phase-front refinement: ${ends} ${state}"
    for axis in time mesh; do
      levels=$(
        for level in 1 2 3 4; do
          if test "${axis}" = time; then
            cells=20
            timestep=$(awk -v level="${level}" 'BEGIN {print 0.01/2^(level-1)}')
          else
            cells=$(awk -v level="${level}" 'BEGIN {print 5*2^(level-1)}')
            timestep=0.0025
          fi
          gmsh -v 0 -1 -setnumber N "${cells}" -setnumber PipeLength "${phase_length}" \
            "${dir}/thermal-hydraulics-hem-heated.geo" -o "${phase_mesh}" || exit $?
          arrivals=$(checkhemphasefront "${cells}" "${timestep}" "$1" "$2" "$3" "${phase_amplitude}") || exit $?
          printf '%s %s\n' "${level}" "${arrivals}"
        done
      ) || exit $?
      printf '%s\n' "${levels}"
      printf '%s\n' "${levels}" | awk -v axis="${axis}" '
        function abs(x) {return x<0 ? -x : x}
        {if(NF!=6 || $1!=NR) bad=1; for(j=2;j<=6;j++) v[NR,j]=$j}
        END {
          for(j=2;j<=6;j++) {
            coarse=abs(v[2,j]-v[1,j]); middle=abs(v[3,j]-v[2,j]); fine=abs(v[4,j]-v[3,j])
            if(middle>2*coarse+1e-4 || fine>0.95*middle+1e-4) bad=1
            if(axis=="time") {
              previous=v[3,j]-v[2,j]; last=v[4,j]-v[3,j]
              ratio=previous==0 ? 0 : last/previous
              if(ratio<0.35 || ratio>0.75) bad=1
            }
            limit=axis=="time" ? 0.01 : 0.015
            if(j==3) limit=axis=="time" ? 0.004 : 0.01
            if(j==6) limit=0.004
            if(fine>limit) bad=1
          }
          if(!(v[4,5]<v[3,5] && v[3,5]<v[2,5] && v[2,5]<v[1,5]) || v[4,5]>0.1) bad=1
          if(bad || NR!=4) {print "HEM nonlinear phase-front " axis "-refinement failure"; exit 1}
        }
      ' || exit 1
    done
  done
done
rm -f "${phase_mesh}"
trap - EXIT HUP INT TERM

for power in 1e6 "(0-1e6)"; do
  echo "Checking HEM backward-Euler time refinement: ${power}"
  levels=$(
    for timestep in 0.02 0.01 0.005 0.0025 0.00125; do
      result=$(${feenox} "${dir}/thermal-hydraulics-hem-time.fee" "TWO_PHASE_MODEL HEM" \
        "${timestep}" "${power}" --ts_type=beuler --ts_adapt_type=none) || exit $?
      printf '%s %s\n' "${timestep}" "${result}"
    done
  ) || exit $?
  printf '%s\n' "${levels}"
  printf '%s\n' "${levels}" | awk '
    function abs(x) {return x<0 ? -x : x}
    function numeric(x) {return x ~ /^[+-]?([0-9]+[.]?[0-9]*|[.][0-9]+)([eE][+-]?[0-9]+)?$/}
    {
      if(NF!=9 || abs($1-0.02/2^(NR-1))>1e-12) bad=1
      for(i=1;i<=NF;i++) if(!numeric($i)) bad=1
      if($2<0 || $2>2e-6 || $3<0 || $3>2e-6 || abs($4-$1/0.4)>2e-6 ||
         !($9>0 && $9<1)) bad=1
      for(j=5;j<=9;j++) value[NR,j]=$j
    }
    END {
      if(NR!=5) bad=1
      for(j=5;j<=9;j++) {
        if(j==8) continue
        for(i=2;i<=4;i++) {
          coarse=value[i,j]-value[i-1,j]
          fine=value[i+1,j]-value[i,j]
          ratio=coarse==0 ? 0 : fine/coarse
          if(ratio<0.35 || ratio>0.7) {
            print "non-first-order time refinement at level",i,"column",j,"ratio",ratio
            bad=1
          }
        }
        limit=j==5 ? 100 : (j==6 ? 0.01 : (j==7 ? 100 : 5e-5))
        if(abs(value[5,j]-value[4,j])>limit) bad=1
      }
      if(bad) print "HEM time-refinement or inventory threshold failed"
      exit bad
    }
  ' || exit 1
  for timestep in 0.02 0.01 0.005 0.0025 0.00125; do
    reference=$(${feenox} "${dir}/thermal-hydraulics-hem-time.fee" "DIM 3" "${timestep}" \
      "${power}" "T_0(x,y,z)=400" 0 --ts_type=beuler --ts_adapt_type=none) || exit $?
    hem=$(${feenox} "${dir}/thermal-hydraulics-hem-time.fee" "TWO_PHASE_MODEL HEM" "${timestep}" \
      "${power}" "T_0(x,y,z)=400" 0 --ts_type=beuler --ts_adapt_type=none) || exit $?
    printf '%s\n%s\n' "${reference}" "${hem}" | awk -v dt="${timestep}" '
      function abs(x) {return x<0 ? -x : x}
      function numeric(x) {return x ~ /^[+-]?([0-9]+[.]?[0-9]*|[.][0-9]+)([eE][+-]?[0-9]+)?$/}
      {
        if(NF!=8 || $1<0 || $1>2e-6 || $2<0 || $2>2e-6 || abs($3-dt/0.4)>2e-6 || $8!=0) bad=1
        for(i=1;i<=NF;i++) {
          if(!numeric($i)) bad=1
          if(NR==1) ref[i]=$i
          else if(i>=4 && i<=7) {
            tolerance=i==4 ? 1e-7 : 1e-8
            if(abs($i-ref[i])>tolerance*(1+abs(ref[i]))) bad=1
          }
        }
      }
      END {if(bad) print "subcooled transient HEM equivalence failed at dt="dt; exit(bad || NR!=2)}
    ' || exit 1
  done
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
