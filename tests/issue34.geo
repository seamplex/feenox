DefineConstant[
  order = {1, Choices{1, 2}},
  epsilon = {0}
];

Point(1) = {epsilon,   epsilon,   epsilon};
Point(2) = {1+epsilon, epsilon,   epsilon};
Point(3) = {1+epsilon, 1+epsilon, epsilon};
Point(4) = {epsilon,   1+epsilon, epsilon};
Point(5) = {epsilon,   epsilon,   1+epsilon};
Point(6) = {1+epsilon, epsilon,   1+epsilon};
Point(7) = {1+epsilon, 1+epsilon, 1+epsilon};
Point(8) = {epsilon,   1+epsilon, 1+epsilon};

Line(1) = {1, 2};
Line(2) = {2, 3};
Line(3) = {3, 4};
Line(4) = {4, 1};
Line(5) = {5, 6};
Line(6) = {6, 7};
Line(7) = {7, 8};
Line(8) = {8, 5};
Line(9) = {1, 5};
Line(10) = {2, 6};
Line(11) = {3, 7};
Line(12) = {4, 8};

Curve Loop(1) = {1, 2, 3, 4};
Plane Surface(1) = {1};
Curve Loop(2) = {5, 6, 7, 8};
Plane Surface(2) = {2};
Curve Loop(3) = {1, 10, -5, -9};
Plane Surface(3) = {3};
Curve Loop(4) = {2, 11, -6, -10};
Plane Surface(4) = {4};
Curve Loop(5) = {3, 12, -7, -11};
Plane Surface(5) = {5};
Curve Loop(6) = {4, 9, -8, -12};
Plane Surface(6) = {6};

Surface Loop(1) = {1, 2, 3, 4, 5, 6};
Volume(1) = {1};

Transfinite Curve {:} = 2;
Transfinite Surface {:};
Recombine Surface {:};
Transfinite Volume {1};

Mesh.ElementOrder = order;
Mesh.SecondOrderIncomplete = 0;
