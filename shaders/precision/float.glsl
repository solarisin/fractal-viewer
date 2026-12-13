// fp32 complex arithmetic: fastest; good while pixel spacing is > ~1e-5 of |z|.
#define CPX vec2
CPX   c_zero()             { return vec2(0.0); }
CPX   c_from(dvec2 v)      { return vec2(v); }
CPX   c_add(CPX a, CPX b)  { return a + b; }
CPX   c_sub(CPX a, CPX b)  { return a - b; }
CPX   c_mul(CPX a, CPX b)  { return vec2(a.x * b.x - a.y * b.y, a.x * b.y + a.y * b.x); }
CPX   c_sqr(CPX a)         { return vec2(a.x * a.x - a.y * a.y, 2.0 * a.x * a.y); }
CPX   c_abs(CPX a)         { return abs(a); }
CPX   c_conj(CPX a)        { return vec2(a.x, -a.y); }
float c_norm2(CPX a)       { return dot(a, a); }
