#!/bin/sh
benchmark_dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
repository_dir=$(CDPATH= cd -- "${benchmark_dir}/../.." && pwd)
feenox=${1:-${FEENOX:-${repository_dir}/src/feenox}}
if ! command -v "${feenox}" >/dev/null 2>&1; then
  echo "FeenoX executable not found: ${feenox}" >&2
  exit 1
fi
if ! "${feenox}" --pdes | grep -qw thermal_hydraulics; then
  echo "FeenoX was not compiled with thermal_hydraulics, skipping benchmark" >&2
  exit 77
fi
if ! command -v gmsh >/dev/null 2>&1; then
  echo "gmsh is required for the PSBT benchmark" >&2
  exit 77
fi

psbt_validate() {
  awk -v n="$1" -v pressure_scale="$2" -v pressure_column="${3:-2}" '
    function abs(x) {return x<0 ? -x : x}
    function numeric(x) {return x ~ /^[+-]?([0-9]+[.]?[0-9]*|[.][0-9]+)([eE][+-]?[0-9]+)?$/}
    {
      for(i=1;i<=NF;i++) if(!numeric($i)) bad=1
    }
    NR==1 {
      if(NF!=5 || $1!=n || $5!=0) bad=1
      for(i=2;i<=4;i++) if($i<0 || $i>1e-7) bad=1
    }
    NR==2 {
      if(NF!=8 || abs($1-1.4)>1e-12 ||
         abs($pressure_column-150.1*98066.5*pressure_scale)>1e-6 ||
         $2<=$3 || $4>=$5 || $6<=0 ||
         !($7>0 && $7<1 && $8>0 && $8<1)) bad=1
    }
    END {
      if(bad || NR!=2) {
        print "invalid PSBT output or physical balance" > "/dev/stderr"; exit 1
      }
    }'
}
