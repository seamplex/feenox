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

checkgmsh

trap 'rm -f issue34-source.msh issue34-target.msh issue34-source.vtk issue34-output.vtk' EXIT

gmsh -v 0 -3 -setnumber order 2 -setnumber epsilon 0 \
  "${dir}/issue34.geo" -o issue34-source.msh || exit $?
gmsh -v 0 -3 -setnumber order 1 -setnumber epsilon 1e-7 \
  "${dir}/issue34.geo" -o issue34-target.msh || exit $?

"${feenox}" "${dir}/issue34-create.fee" || exit $?

answerzero issue34.fee
exitifwrong $?
