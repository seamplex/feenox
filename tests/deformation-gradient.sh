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

checkpde mechanical

stderr=$(mktemp)
trap 'rm -f "${stderr}"' EXIT

check_failure() {
  displacement=$1
  reason=$2

  if "${feenox}" "${dir}/deformation-gradient.fee" "${displacement}" >/dev/null 2>"${stderr}"; then
    echo "${reason} deformation gradient did not fail"
    exit 1
  fi

  if ! grep -q "element 7 has a ${reason} deformation-gradient determinant" "${stderr}" ||
     ! grep -q "at Gauss point 1" "${stderr}"; then
    echo "${reason} deformation gradient did not report the element and Gauss point"
    cat "${stderr}"
    exit 1
  fi
}

check_failure 1 zero
check_failure 2 negative
