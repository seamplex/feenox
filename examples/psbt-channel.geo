// PSBT S1 heated channel, z upward.
Point(1) = {0, 0, 0};
Point(2) = {0, 0, 1.555};
Line(1) = {1, 2};
Transfinite Curve{1} = 512+1;
Physical Point("inlet") = {1};
Physical Point("outlet") = {2};
Physical Curve("pipe") = {1};
