// Mandelbrot set: z' = z^2 + c, z0 = 0, c = pixel.
#define FRACTAL_DEGREE 2.0
#define FRACTAL_HAS_INTERIOR

// Points in the main cardioid or the period-2 bulb never escape; skip them.
bool fractal_interior(dvec2 p) {
    double xq = p.x - 0.25lf;
    double y2 = p.y * p.y;
    double q  = xq * xq + y2;
    if (q * (q + xq) <= 0.25lf * y2) return true;
    double xb = p.x + 1.0lf;
    return xb * xb + y2 <= 0.0625lf;
}

void fractal_init(dvec2 p, out CPX z, out CPX c) {
    c = c_from(p);
    z = c_zero();
}

CPX fractal_step(CPX z, CPX c) { return c_add(c_sqr(z), c); }
