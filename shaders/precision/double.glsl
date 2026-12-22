// Native fp64 complex arithmetic. Most precise, but consumer GPUs run fp64 at
// 1/32..1/64 of fp32 throughput; prefer df64 unless the extra bits are needed.
#define CPX dvec2
CPX   c_zero()             { return dvec2(0.0lf); }
CPX   c_from(dvec2 v)      { return v; }
CPX   c_add(CPX a, CPX b)  { return a + b; }
CPX   c_sub(CPX a, CPX b)  { return a - b; }
CPX   c_mul(CPX a, CPX b)  { return dvec2(a.x * b.x - a.y * b.y, a.x * b.y + a.y * b.x); }
CPX   c_sqr(CPX a)         { return dvec2(a.x * a.x - a.y * a.y, 2.0lf * a.x * a.y); }
CPX   c_abs(CPX a)         { return abs(a); }
CPX   c_conj(CPX a)        { return dvec2(a.x, -a.y); }
float c_norm2(CPX a)       { return float(dot(a, a)); }
// Circle geometry (Apollonian gasket): |v|^2 - r2 and inversion v * r2 / |v|^2.
float c_norm2_minus(CPX v, double r2) { return float(dot(v, v) - r2); }
CPX   c_invert(CPX v, double r2)      { return v * (r2 / dot(v, v)); }
