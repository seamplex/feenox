function abs(x) {return x<0 ? -x : x}
function numeric(x) {return x ~ /^[+-]?([0-9]+[.]?[0-9]*|[.][0-9]+)([eE][+-]?[0-9]+)?$/}
/^#/ {next}
{
  if(NF!=15 || ($1!=512 && $1!=1024)) bad=1
  for(i=1;i<=NF;i++) if(!numeric($i)) bad=1
  grid=$1
  key=grid SUBSEP $2 SUBSEP $3 SUBSEP $4 SUBSEP $5
  if(seen[key]++) bad=1
  a[key]=$12
  if(!count[grid] || $12<minimum[grid]) minimum[grid]=$12
  if(!count[grid] || $12>maximum[grid]) maximum[grid]=$12
  count[grid]++
  if(!($12>0 && $12<1)) bad=1
  for(i=13;i<=15;i++) {
    if($i<0 || $i>1e-7) bad=1
    if($i>balance[i]) balance[i]=$i
  }
}
END {
  split("0.99 1 1.01",p," "); split("0.985 1 1.015",g," ")
  split("0.99 1 1.01",q," "); split("-1 0 1",t," ")
  for(grid=512;grid<=1024;grid*=2) {
    for(i=1;i<=3;i++) for(j=1;j<=3;j++) for(k=1;k<=3;k++) for(l=1;l<=3;l++) {
      key=grid SUBSEP p[i] SUBSEP g[j] SUBSEP q[k] SUBSEP t[l]
      if(seen[key]!=1) bad=1
      value=a[key]
      if(i<3) {edges++; if(value<=a[grid SUBSEP p[i+1] SUBSEP g[j] SUBSEP q[k] SUBSEP t[l]]) bad=1}
      if(j<3) {edges++; if(value<=a[grid SUBSEP p[i] SUBSEP g[j+1] SUBSEP q[k] SUBSEP t[l]]) bad=1}
      if(k<3) {edges++; if(value>=a[grid SUBSEP p[i] SUBSEP g[j] SUBSEP q[k+1] SUBSEP t[l]]) bad=1}
      if(l<3) {edges++; if(value>=a[grid SUBSEP p[i] SUBSEP g[j] SUBSEP q[k] SUBSEP t[l+1]]) bad=1}
      if(grid==1024) {
        correction=a[512 SUBSEP p[i] SUBSEP g[j] SUBSEP q[k] SUBSEP t[l]]-value
        if(correction<=0 || correction>0.001) bad=1
        if(correction>maxcorrection) maxcorrection=correction
      }
    }
    printf "N=%d nominal=%.15g minimum=%.15g maximum=%.15g\n",
      grid,a[grid SUBSEP 1 SUBSEP 1 SUBSEP 1 SUBSEP 0],minimum[grid],maximum[grid]
  }
  printf "monotonic_edges=%d largest_mesh_correction=%.15g\n",edges,maxcorrection
  printf "maximum_balance_errors mass=%.15g energy=%.15g momentum=%.15g\n",
    balance[13],balance[14],balance[15]
  printf "measured_reference_residual_range=[%.15g,%.15g]\n",minimum[1024]-0.311,maximum[1024]-0.311
  printf "recalculated_reference_residual_range=[%.15g,%.15g]\n",minimum[1024]-0.296,maximum[1024]-0.296
  printf "measured_plus_minus_0.030_residual_range=[%.15g,%.15g]\n",minimum[1024]-0.341,maximum[1024]-0.281
  if(count[512]!=81 || count[1024]!=81 || edges!=432 || bad) {
    print "invalid ensemble, physical checks, monotonicity or mesh correction" > "/dev/stderr"
    exit 1
  }
  print "Sampled sensitivity envelopes, not confidence intervals; no experimental acceptance test."
}
