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

checkgsl

answer fit1d.fee "1 0 1"
exitifwrong $?

answerdiff fit1d_gradient.fee
exitifwrong $?

answer fit1d_sigma.fee "0.158114"
exitifwrong $?

answer fit1d_range.fee "2 1"
exitifwrong $?
