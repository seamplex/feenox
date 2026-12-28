If (!Exists(N))
  N = 64;
EndIf
Point(1) = {0, 0, 0};
Point(2) = {0, 0, 1.555};
Line(1) = {1, 2};
Transfinite Curve{1} = N+1;
If (Exists(Orientation))
  If (Orientation)
    ReverseMesh Curve{1};
  EndIf
EndIf
Physical Point("inlet") = {1};
Physical Point("outlet") = {2};
Physical Curve("pipe") = {1};
