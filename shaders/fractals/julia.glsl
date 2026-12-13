// Julia set: z' = z^2 + k, z0 = pixel, k = (u_params[0], u_params[1]).
#define FRACTAL_DEGREE 2.0

void fractal_init(dvec2 p, out CPX z, out CPX c) {
    z = c_from(p);
    c = c_from(dvec2(u_params[0], u_params[1]));
}

CPX fractal_step(CPX z, CPX c) { return c_add(c_sqr(z), c); }
