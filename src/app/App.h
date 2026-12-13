#pragma once

#include <string>
#include <vector>

namespace fv {

struct AppOptions {
    bool bench = false;          // print GPU/CPU timings for a set of views, then exit
    std::string exportPath;      // render the default view to this PNG, then exit
    int width = 1600;
    int height = 900;

    // Optional starting state (also applies to --export).
    std::string fractal;         // fractal id, e.g. "mandelbrot"
    bool hasView = false;
    std::string centerX, centerY;  // decimal strings, any number of digits
    double viewHeight = 0;
    std::vector<float> params;   // fractal parameters, in FractalDef order
    std::string precision;       // auto | float | df64 | double
    bool cpu = false;
    int iterations = 0;          // 0 = automatic
};

int runApp(const AppOptions& options);

} // namespace fv
