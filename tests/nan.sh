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

stdout=$(mktemp)
stderr=$(mktemp)
trap 'rm -f "${stdout}" "${stderr}"' EXIT

if "${feenox}" "${dir}/nan-default.fee" >"${stdout}" 2>"${stderr}"; then
  echo "default NaN policy did not fail"
  exit 1
fi
if ! grep -q "NaN or infinite result while evaluating an expression" "${stderr}" ||
   ! grep -q "argument greater than one to function asin" "${stderr}"; then
  echo "default NaN policy did not report the expected diagnostic"
  exit 1
fi

if ! "${feenox}" "${dir}/nan.fee" dont_quit >"${stdout}" 2>"${stderr}"; then
  echo "dont_quit NaN policy failed"
  exit 1
fi
if [ "$(cat "${stdout}")" != "0
continued" ] ||
   ! grep -q "NaN or infinite result while evaluating an expression" "${stderr}"; then
  echo "dont_quit NaN policy did not report and continue"
  exit 1
fi

if "${feenox}" "${dir}/nan.fee" dont_report >"${stdout}" 2>"${stderr}"; then
  echo "dont_report NaN policy did not fail"
  exit 1
fi
if [ -s "${stderr}" ]; then
  echo "dont_report NaN policy emitted a diagnostic"
  exit 1
fi

if ! "${feenox}" "${dir}/nan.fee" dont_quit+dont_report >"${stdout}" 2>"${stderr}"; then
  echo "silent continue NaN policy failed"
  exit 1
fi
if [ "$(cat "${stdout}")" != "0
continued" ] || [ -s "${stderr}" ]; then
  echo "silent continue NaN policy produced unexpected output"
  exit 1
fi
