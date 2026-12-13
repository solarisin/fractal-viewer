// Burning Ship: z' = (|Re z| + i|Im z|)^2 + c. The imaginary axis is flipped so
// the ship appears upright.
#define FRACTAL_DEGREE 2.0

void fractal_init(dvec2 p, out CPX z, out CPX c) {
    c = c_from(dvec2(p.x, -p.y));
    z = c_zero();
}

CPX fractal_step(CPX z, CPX c) { return c_add(c_sqr(c_abs(z)), c); }
