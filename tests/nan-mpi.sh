#!/bin/sh
for i in . tests; do
  if [ -e "${i}/functions.sh" ]; then
    . "${i}/functions.sh"
  fi
done
if [ -z "${functions_found}" ]; then
  echo "could not find functions.sh"
  exit 1
fi

checkpetsc
checkmpirun

stdout=$(mktemp)
stderr=$(mktemp)
trap 'rm -f "${stdout}" "${stderr}"' EXIT

if mpirun -n 2 --map-by :OVERSUBSCRIBE "${feenox}" "${dir}/nan-mpi.fee" >"${stdout}" 2>"${stderr}"; then
  echo "MPI NaN policy did not fail"
  exit 1
fi

echo stdout
cat $stdout
echo stderr
cat $stderr

for rank in 0 1; do
  if ! grep -q "\\[${rank}\\] error: NaN or infinite result while evaluating an expression" "${stderr}"; then
    echo "MPI NaN policy did not report rank ${rank}"
    exit 1
  fi
done

exit 0
