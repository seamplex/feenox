Point(1) = {0, 0, 0};
Point(2) = {1, 0, 0};
Point(3) = {2, 1, 0};
Point(4) = {2, -1, 0};
Point(5) = {3, 0, 0};
Point(6) = {4, 0, 0};
Line(1) = {1, 2};
Line(2) = {2, 3};
Line(3) = {3, 5};
Line(4) = {2, 4};
Line(5) = {4, 5};
Line(6) = {5, 6};
If (!Exists(N))
  N = 4;
EndIf
Transfinite Curve{1:6} = N+1;
If (Exists(Orientation))
  If (Orientation)
    ReverseMesh Curve{1, 2, 3, 6};
  EndIf
EndIf
Physical Point("inlet") = {1};
Physical Point("outlet") = {6};
Physical Curve("lead") = {1, 6};
Physical Curve("upper") = {2, 3};
Physical Curve("lower") = {4, 5};
