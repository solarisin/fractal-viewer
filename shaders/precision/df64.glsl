// "Double-float" (df64) arithmetic: each real is an unevaluated sum hi + lo of two
// fp32 values, giving ~47 bits of mantissa while running entirely on fp32 units.
// `precise` stops the compiler from reassociating or contracting the error-free
// transformations below. A complex number is vec4(re.hi, re.lo, im.hi, im.lo).
#define CPX vec4

vec2 df_from(double d) {
    float hi = float(d);
    return vec2(hi, float(d - double(hi)));
}
vec2 df_quick_two_sum(float a, float b) {
    precise float s = a + b;
    precise float e = b - (s - a);
    return vec2(s, e);
}
vec2 df_two_sum(float a, float b) {
    precise float s = a + b;
    precise float v = s - a;
    precise float e = (a - (s - v)) + (b - v);
    return vec2(s, e);
}
vec2 df_two_prod(float a, float b) {
    precise float p = a * b;
    precise float e = fma(a, b, -p);
    return vec2(p, e);
}
vec2 df_add(vec2 a, vec2 b) {
    precise vec2 s = df_two_sum(a.x, b.x);
    precise vec2 t = df_two_sum(a.y, b.y);
    s.y += t.x;
    s = df_quick_two_sum(s.x, s.y);
    s.y += t.y;
    return df_quick_two_sum(s.x, s.y);
}
vec2 df_sub(vec2 a, vec2 b) { return df_add(a, -b); }
vec2 df_mul(vec2 a, vec2 b) {
    precise vec2 p = df_two_prod(a.x, b.x);
    p.y += a.x * b.y + a.y * b.x;
    return df_quick_two_sum(p.x, p.y);
}
vec2 df_sqr(vec2 a) {
    precise vec2 p = df_two_prod(a.x, a.x);
    p.y += 2.0 * a.x * a.y;
    return df_quick_two_sum(p.x, p.y);
}
vec2 df_abs(vec2 a) { return a.x < 0.0 ? -a : a; }

CPX   c_zero()             { return vec4(0.0); }
CPX   c_from(dvec2 v)      { return vec4(df_from(v.x), df_from(v.y)); }
CPX   c_add(CPX a, CPX b)  { return vec4(df_add(a.xy, b.xy), df_add(a.zw, b.zw)); }
CPX   c_sub(CPX a, CPX b)  { return vec4(df_sub(a.xy, b.xy), df_sub(a.zw, b.zw)); }
CPX   c_mul(CPX a, CPX b) {
    return vec4(df_sub(df_mul(a.xy, b.xy), df_mul(a.zw, b.zw)),
                df_add(df_mul(a.xy, b.zw), df_mul(a.zw, b.xy)));
}
CPX   c_sqr(CPX a) {
    vec2 re = df_sub(df_sqr(a.xy), df_sqr(a.zw));
    vec2 im = df_mul(a.xy, a.zw) * 2.0;   // scaling by 2 is exact
    return vec4(re, im);
}
CPX   c_abs(CPX a)         { return vec4(df_abs(a.xy), df_abs(a.zw)); }
CPX   c_conj(CPX a)        { return vec4(a.xy, -a.zw); }
float c_norm2(CPX a)       { return a.x * a.x + a.z * a.z; }
vec2 df_div(vec2 a, vec2 b) {
    float q1 = a.x / b.x;
    vec2 r = df_sub(a, df_mul(vec2(q1, 0.0), b));
    float q2 = r.x / b.x;
    r = df_sub(r, df_mul(vec2(q2, 0.0), b));
    float q3 = r.x / b.x;
    return df_add(df_quick_two_sum(q1, q2), vec2(q3, 0.0));
}
vec2 df_norm2(CPX v) { return df_add(df_sqr(v.xy), df_sqr(v.zw)); }
// Circle geometry (Apollonian gasket): |v|^2 - r2 and inversion v * r2 / |v|^2.
float c_norm2_minus(CPX v, double r2) { vec2 d = df_sub(df_norm2(v), df_from(r2)); return d.x + d.y; }
CPX   c_invert(CPX v, double r2) {
    vec2 k = df_div(df_from(r2), df_norm2(v));
    return vec4(df_mul(v.xy, k), df_mul(v.zw, k));
}
