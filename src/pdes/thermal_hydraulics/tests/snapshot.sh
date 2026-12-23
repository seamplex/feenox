#!/bin/sh
set -eu
root=$(CDPATH= cd -- "$(dirname "$0")/../../../.." && pwd)
feenox=${1:-"${root}/src/feenox"}
if ! command -v gmsh >/dev/null 2>&1; then
  echo "gmsh is required for thermal-hydraulics snapshot tests" >&2
  exit 77
fi
work=$(mktemp -d "${TMPDIR:-/tmp}/feenox-th-snapshot-XXXXXX")
mesh="${work}/mesh.msh"
snapshot="${work}/step.petsc"
baseline="${work}/baseline"
captured="${work}/captured"
replayed="${work}/replayed"
diagnostic="${work}/diagnostic"
trap 'rm -f "${mesh}" "${snapshot}" "${baseline}" "${captured}" "${replayed}" "${diagnostic}"; rmdir "${work}"' EXIT
trap 'exit 1' HUP INT TERM
cd "${root}"

checkreplay() {
  awk -v endtime="$1" -v limit="${2:-0}" -v size="${3:-60}" -v normlimit="${4:-0}" '
    function abs(x) {return x<0 ? -x : x}
    function numeric(x) {return x ~ /^[+-]?([0-9]+[.]?[0-9]*|[.][0-9]+)([eE][+-]?[0-9]+)?$/}
    /^TH_REPLAY / {
      header++
      split($2,a,"="); if(abs(a[2]-endtime)>1e-12) bad=1
      split($6,a,"="); norm=a[2]
      if(!numeric(norm) || norm<0 || (normlimit>0 && norm>normlimit)) bad=1
      split($7,a,"="); if(a[2]!=0 || NF!=7) bad=1
    }
    /^TH_BLOCK iterate / {
      blocks++
      split($4,a,"="); counts+=a[2]
      split($5,a,"="); squares+=a[2]^2
    }
    /^TH_ROW iterate / {rows++}
    /^TH_MOMENTUM / {
      momentum++
      split($2,a,"="); direct=a[2]
      split($3,a,"="); estimated=a[2]
      if(!numeric(direct) || !numeric(estimated) || direct<0 || estimated<0 ||
         (limit>0 && (direct>limit || estimated>limit))) bad=1
    }
    END {
      if(bad || header!=1 || blocks!=6 || rows!=size || rows!=counts || momentum!=1 ||
         abs(squares-norm^2)>1e-10*norm^2+1e-50) exit 1
    }
  ' "${replayed}"
}

for orientation in 0 1; do
  sign=1
  if [ "${orientation}" = 1 ]; then sign="(0-1)"; fi
  gmsh -v 0 -1 -setnumber N 16 -setnumber Orientation "${orientation}" \
    tests/thermal-hydraulics-hem-branching.geo -o "${mesh}"
  set -- tests/thermal-hydraulics-hem-tee-transient.fee \
    1 7.64e5 7.64e5 "(0-2e5)" 0 "${mesh}" "${sign}" unused=0 \
    "mdot=(0-flow1)" "mdot=(0-flow2)" "p=1e6 h=stream(t)" 16 0.2 0.4 0.2
  "${feenox}" "$@" --ts_type=beuler --ts_adapt_type=none --ts_max_step_rejections=0 \
    --snes_linesearch_max_it=10 --snes_max_it=200 --snes_monitor --snes_converged_reason \
    --thermal_hydraulics_snapshot="${snapshot}" > "${baseline}"
  awk '
    function numeric(x) {return x ~ /^[+-]?([0-9]+[.]?[0-9]*|[.][0-9]+)([eE][+-]?[0-9]+)?$/}
    /SNES Function norm/ {norm=$NF; monitored=1; next}
    /Nonlinear solve converged/ {
      if(!monitored || !numeric(norm) || norm<0 || norm>1e-7) bad=1
      monitored=0; solves++; next
    }
    {for(i=1;i<=NF;i++) if(!numeric($i)) bad=1}
    NF==9 {
      if($1!=samples*0.2) bad=1
      if(samples==0 && !($9>0 && $9<1)) bad=1
      if(samples==2 && ($5<564000 || $5>762000 || $9!=0)) bad=1
      samples++; next
    }
    NF==8 {
      balances++
      for(i=1;i<=6;i++) if($i<0 || $i>1e-7) bad=1
      if($7<0 || $8<0 || $8>1e-8) bad=1
      next
    }
    NF==7 {responses++; next}
    {bad=1}
    END {exit(bad || monitored || solves!=3 || samples!=3 || balances!=1 || responses!=1)}
  ' "${baseline}" || {
    echo "HEM cold-inflow Newton failure: orientation=${orientation}" >&2
    cat "${baseline}" >&2
    exit 1
  }
  "${feenox}" "$@" --thermal_hydraulics_replay="${snapshot}" > "${replayed}"
  checkreplay 0.4 1e-4 324 1e-7
  echo "Cold-inflow Newton trajectory and exact replay: orientation=${orientation} PASS"
done

for orientation in 0 1; do
  sign=1
  entering=inlet
  leaving=outlet
  if [ "${orientation}" = 1 ]; then
    sign="(0-1)"
    entering=outlet
    leaving=inlet
  fi
  gmsh -v 0 -1 -setnumber N 2 -setnumber Orientation "${orientation}" \
    tests/thermal-hydraulics-hem-parallel.geo -o "${mesh}"
  set -- tests/thermal-hydraulics-hem-parallel-transient.fee "${mesh}" \
    "${sign}" "${sign}" 1.5e6 1 1e7 0 0 0 0 "${entering}" "${leaving}" 0.28 2 0.04
  "${feenox}" "$@" --ts_type=beuler --ts_adapt_type=none --ts_max_step_rejections=0 > "${baseline}"
  "${feenox}" "$@" --ts_type=beuler --ts_adapt_type=none --ts_max_step_rejections=0 \
    --thermal_hydraulics_snapshot="${snapshot}" > "${captured}"
  cmp "${baseline}" "${captured}"
  "${feenox}" "$@" --thermal_hydraulics_replay="${snapshot}" --snes_max_it=0 > "${replayed}"
  checkreplay 0.28 2e-4
  if "${feenox}" tests/thermal-hydraulics-hem-parallel-transient.fee "${mesh}" \
      "${sign}" "${sign}" 1.5e6 1 2e7 0 0 0 0 "${entering}" "${leaving}" 0.28 2 0.04 \
      --thermal_hydraulics_replay="${snapshot}" > "${diagnostic}" 2>&1; then
    echo "expected rejection of a snapshot with different material heat input" >&2
    exit 1
  fi
  grep -q "do not match this input" "${diagnostic}"
done

if "${feenox}" src/pdes/thermal_hydraulics/tests/snapshot.fee "${mesh}" \
    --ts_type=bdf --thermal_hydraulics_snapshot="${snapshot}" > "${diagnostic}" 2>&1; then
  echo "expected rejection of non-backward-Euler snapshot capture" >&2
  exit 1
fi
grep -q "capture currently requires --ts_type=beuler" "${diagnostic}"
rm -f "${snapshot}"
if "${feenox}" src/pdes/thermal_hydraulics/tests/snapshot.fee "${mesh}" \
    --ts_type=beuler --ts_adapt_type=none --ts_max_step_rejections=0 --snes_max_it=1 \
    --thermal_hydraulics_snapshot="${snapshot}" > "${diagnostic}" 2>&1; then
  echo "expected the forced one-iteration transient solve to fail" >&2
  exit 1
fi
"${feenox}" src/pdes/thermal_hydraulics/tests/snapshot.fee "${mesh}" \
  --thermal_hydraulics_replay="${snapshot}" --snes_max_it=0 > "${replayed}"
checkreplay 0.04
echo "Frozen Newton capture/replay, equation blocks, momentum comparison and model rejection: PASS"

"${feenox}" src/pdes/thermal_hydraulics/tests/snapshot.fee "${mesh}" 1e4 \
  --ts_type=beuler --ts_adapt_type=none --ts_max_step_rejections=0 \
  --thermal_hydraulics_snapshot="${snapshot}" > "${baseline}"
"${feenox}" src/pdes/thermal_hydraulics/tests/snapshot.fee "${mesh}" 1e4 \
  --thermal_hydraulics_replay="${snapshot}" --snes_max_it=0 > "${replayed}"
checkreplay 0.04 2e-4
"${feenox}" src/pdes/thermal_hydraulics/tests/snapshot.fee "${mesh}" 1e4 \
  --ts_type=bdf --ts_adapt_type=none --ts_max_step_rejections=0 > "${baseline}"

for orientation in 0 1; do
  sign=1
  entering=inlet
  leaving=outlet
  if [ "${orientation}" = 1 ]; then
    sign="(0-1)"
    entering=outlet
    leaving=inlet
  fi
  gmsh -v 0 -1 -setnumber N 8 -setnumber Orientation "${orientation}" \
    tests/thermal-hydraulics-hem-parallel.geo -o "${mesh}"
  set -- tests/thermal-hydraulics-hem-parallel-transient.fee "${mesh}" \
    "${sign}" "${sign}" 7.64e5 1 "(0-4e6)" 0 0 0 0 "${entering}" "${leaving}" 0.56 8 0.00125 0.04
  "${feenox}" "$@" --ts_type=beuler --ts_adapt_type=none --ts_max_step_rejections=0 \
    --snes_linesearch_max_it=10 --snes_max_it=200 --snes_monitor --snes_converged_reason \
    --thermal_hydraulics_snapshot="${snapshot}" > "${baseline}"
  awk '
    /SNES Function norm/ {norm=$NF; monitored=1}
    /Nonlinear solve converged/ {
      if(!monitored || norm<0 || norm>1e-7) bad=1
      monitored=0; solves++
    }
    END {exit(bad || monitored || solves!=449)}
  ' "${baseline}" || {
    echo "HEM saturation-crossing Newton residual failure: orientation=${orientation}" >&2
    cat "${baseline}" >&2
    exit 1
  }
  "${feenox}" "$@" --thermal_hydraulics_replay="${snapshot}" > "${replayed}"
  checkreplay 0.56 2e-4 240
  echo "Saturation-crossing Newton trajectory and replay: orientation=${orientation} PASS"
  for configuration in "8 0.04 0.2 7.64e5 0" "8 0.005 0.2 7.64e5 0" \
                       "8 0.04 1.2 7.64e5 (0-4e6)" "8 0.02 1.2 7.64e5 (0-4e6)" \
                       "8 0.01 1.2 7.64e5 (0-4e6)" "16 0.005 1.2 7.64e5 (0-4e6)" \
                       "8 0.00125 1.2 7.64e5 (0-4e6)" "8 0.000625 1.2 7.64e5 (0-4e6)" \
                       "2 0.005 1 7.6e5 1e7" "4 0.005 1 7.6e5 1e7"; do
    set -- ${configuration}
    cells=$1
    timestep=$2
    endtime=$3
    initial_h=$4
    heat=$5
    gmsh -v 0 -1 -setnumber N "${cells}" -setnumber Orientation "${orientation}" \
      tests/thermal-hydraulics-hem-parallel.geo -o "${mesh}"
    "${feenox}" tests/thermal-hydraulics-hem-parallel-transient.fee "${mesh}" \
      "${sign}" "${sign}" "${initial_h}" 1 "${heat}" 0 0 0 0 "${entering}" "${leaving}" \
      "${endtime}" "${cells}" "${timestep}" 0.04 \
      --ts_type=beuler --ts_adapt_type=none --ts_max_step_rejections=0 \
      --snes_linesearch_max_it=10 --snes_max_it=200 > "${baseline}"
    awk -v endtime="${endtime}" -v heat="${heat}" -v initial_h="${initial_h}" '
      function abs(x) {return x<0 ? -x : x}
      function numeric(x) {return x ~ /^[+-]?([0-9]+[.]?[0-9]*|[.][0-9]+)([eE][+-]?[0-9]+)?$/}
      {for(i=1;i<=NF;i++) if(!numeric($i)) bad=1}
      NF==10 {
        if(summaries || abs($1-samples*0.04)>1e-10) bad=1
        samples++
        if(samples==1) for(i=8;i<=10;i++) initial[i]=$i
        if(heat=="0" || $1<=0.2+1e-10) {
          for(i=2;i<=4;i++) if(abs($i-initial_h)>1e-6) bad=1
          for(i=8;i<=10;i++) if(abs($i/initial[i]-1)>1e-9) bad=1
        }
        if(heat!="0" && abs($1-endtime)<1e-10) {
          if(heat=="1e7") {
            for(i=2;i<=4;i++) if($i<initial_h+1000) bad=1
            for(i=5;i<=7;i++) if(!($i>0 && $i<1)) bad=1
          } else {
            for(i=2;i<=4;i++) if($i>initial_h-1000) bad=1
            for(i=5;i<=7;i++) if($i!=0) bad=1
          }
        }
        next
      }
      {
        summaries++
        if(summaries==1) {
          if(NF!=8) bad=1
          for(i=1;i<=7;i++) if($i<0 || $i>1e-7) bad=1
          if($8<0 || $8>1e-8) bad=1
        } else if(summaries==2) {
          if(NF!=6) bad=1
        } else if(summaries==3) {
          if(NF!=8) bad=1
          if(heat=="0" && ($4>1e-9 || $5>1e-9 || $6>1e-7 || $8>1e-9)) bad=1
          if(heat!="0" && ($6<1e-3 || $8<1e-4)) bad=1
        } else bad=1
      }
      END {exit(bad || summaries!=3 || samples!=int(endtime/0.04+0.5)+1)}
    ' "${baseline}" || {
      echo "HEM startup/phase-front failure: orientation=${orientation}, N=${cells}, dt=${timestep}, heat=${heat}" >&2
      cat "${baseline}" >&2
      exit 1
    }
  done
done
echo "Consistent HEM startup, condensation and coarse boiling, forward/reverse: PASS"
