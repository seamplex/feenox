Include "thermal-hydraulics-tee.geo";
If (Exists(Orientation))
  If (Orientation)
    ReverseMesh Curve{1, 3};
  EndIf
EndIf
