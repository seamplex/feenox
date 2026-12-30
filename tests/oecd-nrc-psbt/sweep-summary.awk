function abs(x) {return x<0 ? -x : x}
function numeric(x) {return x ~ /^[+-]?([0-9]+[.]?[0-9]*|[.][0-9]+)([eE][+-]?[0-9]+)?$/}
function invalid(message) {print message > "/dev/stderr"; bad=1}
BEGIN {
  OFMT="%.15g"; CONVFMT="%.15g"
  if(summary=="") summary="/dev/stderr"
  if(coarse<2 || fine!=2*coarse) invalid("expected coarse>=2 and fine=2*coarse")
}
/^#/ || NF==0 {next}
FNR==NR {
  if(NF!=10 || $1 in input) invalid("invalid or duplicate sweep input: " $0)
  input[$1]=$0; id[++cases]=$1
  pressure[$1]=$2*98066.5
  flow[$1]=$3*1e6/3600*$6*1e-6
  power[$1]=$4*1000
  measured[$1]=$9; recalculated[$1]=$10
  if(($9=="NA")!=($10=="NA") ||
     ($9!="NA" && (!numeric($9) || !numeric($10)))) invalid("invalid reference: " $1)
  next
}
{
  run=$1; n=$2
  if(NF!=13 || !(run in input) ||
     (n!=coarse && n!=fine && n!=4*coarse && n!=8*coarse) || (run,n) in status)
    invalid("unexpected or duplicate sweep output: " $0)
  status[run,n]=$3
  if($3=="solver_failed" || $3=="invalid_output" || $3=="unsupported_properties") {
    for(j=4;j<=13;j++) if($j!="NA") invalid("numeric fields in failed solve: " $0)
    next
  }
  if($3!="ok") invalid("unknown solve status: " $3)
  for(j=4;j<=13;j++) if(!numeric($j)) invalid("nonnumeric successful solve: " $0)
  if(abs($4-pressure[run])>1e-6 || $4<=$5 || $6>=$7 || $8<=0 ||
     $9<0 || $9>1 || $10<0 || $10>1) invalid("invalid physical state: " $0)
  for(j=11;j<=13;j++) if($j<0 || $j>1e-7) invalid("physical balance failure: " $0)
  if(abs(flow[run]*($7-$6)/power[run]-1)>1e-7)
    invalid("published-input energy balance failure: " $0)
  alpha[run,n]=$10
  quality[run,n]=$9
}
END {
  if(cases!=126) invalid("expected all 126 S1--S4 cases")
  for(i=1;i<=cases;i++) {
    run=id[i]
    if(!((run,coarse) in status) || !((run,fine) in status))
      invalid("missing mesh level for " run)
    last[run]=fine
    for(n=4*coarse;n<=8*coarse;n*=2) if((run,n) in status) {
      if(!((run,n/2) in status) || status[run,n/2]!="ok" || status[run,n/4]!="ok")
        invalid("unexpected refinement for " run)
      last[run]=n
    }
  }
  if(bad) exit 1
  if(mode=="refine") {
    for(i=1;i<=cases;i++) {
      run=id[i]; n=last[run]
      if(n<8*coarse && status[run,n]=="ok" && status[run,n/2]=="ok" &&
         abs(alpha[run,n]-alpha[run,n/2])>0.001) print input[run]
    }
    exit 0
  }
  print "# run status N_previous N_final alpha_previous alpha_final abs_mesh_delta measured recalculated residual_measured residual_recalculated"
  for(i=1;i<=cases;i++) {
    run=id[i]; s=substr(run,1,1); count[s]++; n=last[run]; previous=n/2
    if(status[run,previous]!="ok" || status[run,n]!="ok") {
      state="failed"
      if(status[run,previous]=="unsupported_properties" && status[run,n]=="unsupported_properties") {
        state="unsupported_properties"; unsupported[s]++
      } else failed[s]++
      print run,state,previous,n,"NA NA NA",measured[run],recalculated[run],"NA NA"
      continue
    }
    successful[s]++
    if(n>fine) refined[s]++
    if(quality[run,n]==0) subcooled[s]++
    delta=abs(alpha[run,n]-alpha[run,previous])
    if(delta>max_delta[s]) {max_delta[s]=delta; max_case[s]=run}
    state="ok"
    if(delta>0.001) {state="mesh_warning"; warnings[s]++}
    if(measured[run]=="NA") {
      print run,state,previous,n,alpha[run,previous],alpha[run,n],delta,"NA NA NA NA"
    } else {
      references[s]++
      e=alpha[run,n]-measured[run]; r=alpha[run,n]-recalculated[run]
      bias[s]+=e; mae[s]+=abs(e); squared[s]+=e*e
      rbias[s]+=r; rmae[s]+=abs(r); rsquared[s]+=r*r
      if(abs(e)>max_error[s]) max_error[s]=abs(e)
      if(abs(r)>max_rerror[s]) max_rerror[s]=abs(r)
      printf "%s %s %d %d %.15g %.15g %.15g %s %s %.15g %.15g\n",
        run,state,previous,n,alpha[run,previous],alpha[run,n],delta,measured[run],recalculated[run],e,r
    }
  }
  print "# Absolute void fractions; residual = HEM minus reference. No experimental pass threshold." > summary
  print "# Latest consecutive meshes measure a correction, not an observed convergence order." > summary
  print "# series cases successful zero_quality mesh_warnings references bias_measured MAE_measured RMSE_measured max_abs_measured bias_recalculated MAE_recalculated RMSE_recalculated max_abs_recalculated max_mesh_delta" > summary
  for(s=1;s<=4;s++) {
    printf "S%d %d %d %d %d %d",s,count[s],successful[s],subcooled[s],warnings[s],references[s] > summary
    m=references[s]
    if(m) {
      printf " %.15g %.15g %.15g %.15g %.15g %.15g %.15g %.15g",
        bias[s]/m,mae[s]/m,sqrt(squared[s]/m),max_error[s],
        rbias[s]/m,rmae[s]/m,sqrt(rsquared[s]/m),max_rerror[s] > summary
    } else printf " NA NA NA NA NA NA NA NA" > summary
    printf " %.15g\n",max_delta[s] > summary
    printf "# S%d unsupported_properties=%d numerical_failures=%d additionally_refined=%d max_mesh_case=%s\n",
      s,unsupported[s],failed[s],refined[s],max_case[s] > summary
    failures+=failed[s]; mesh_warnings+=warnings[s]; unsupported_cases+=unsupported[s]
  }
  if(failures || mesh_warnings || unsupported_cases) {
    printf "PSBT sweep: %d unsupported-property cases, %d numerical failures, %d mesh corrections above 0.001\n",
      unsupported_cases,failures,mesh_warnings > "/dev/stderr"
    exit 1
  }
}
