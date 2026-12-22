// Apollonian gasket geometry: outer unit circle at the origin, three inner
// circles of radius r = 2*sqrt(3) - 3 centered at distance 1 - r, at angles
// 90, 210 and 330 degrees. Dual circles: the central gap's has center 0 and
// radius (1 - r)/2; each outer gap's has radius sqrt(3) and center at distance
// 2, opposite the inner circle it does not touch.
//
// Deep zooms need the circles tangent to fp64 accuracy. Keep these as functions:
// const double/dvec2 arrays indexed at run time came back with only fp32 accuracy
// on the NVIDIA driver, which froze the picture below a view height of ~1e-7.
const double kInnerR2 = 0.21539030917347247768lf;  // r^2 = 21 - 12*sqrt(3)
dvec2 innerCenter(int k) {
    if (k == 0) return dvec2(0.0lf, 0.53589838486224541295lf);
    return dvec2(k == 1 ? -0.46410161513775458705lf : 0.46410161513775458705lf, -0.26794919243112270647lf);
}
dvec2 dualCenter(int k) {
    if (k == 0) return dvec2(0.0lf);
    if (k == 1) return dvec2(0.0lf, -2.0lf);
    return dvec2(k == 2 ? 1.73205080756887729353lf : -1.73205080756887729353lf, 1.0lf);
}
double dualR2(int k) { return k == 0 ? 0.07179676972449082589lf : 3.0lf; }  // 7 - 4*sqrt(3), 3, 3, 3
