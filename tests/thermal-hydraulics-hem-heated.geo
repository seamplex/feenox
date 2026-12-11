Include "relap7-pipe.geo";
If (!Exists(N))
  N = 20;
EndIf
Transfinite Curve{1} = N+1;
