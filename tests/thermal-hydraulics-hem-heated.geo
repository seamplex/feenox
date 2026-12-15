Include "relap7-pipe.geo";
If (!Exists(N))
  N = 20;
EndIf
Transfinite Curve{1} = N+1;
If (Exists(PipeLength))
  Dilate {{0, 0, 0}, PipeLength/2} { Curve{1}; }
EndIf
If (Exists(Orientation))
  If (Orientation)
    ReverseMesh Curve{1};
  EndIf
EndIf
If (Exists(Vertical))
  If (Vertical)
    Rotate {{0, 1, 0}, {0, 0, 0}, -Pi/2} { Curve{1}; }
  EndIf
EndIf
