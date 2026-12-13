#pragma once

#include "core/ViewState.h"
#include "fractals/FractalDef.h"

#include <glad/gl.h>

#include <array>
#include <map>
#include <optional>
#include <string>

namespace fv {

enum class Precision { Float, DoubleFloat, Double };
const char* precisionName(Precision p);

// R32F texture of smooth iteration counts; the hand-off between the compute
// stage (GPU or CPU) and the colorize stage.
class IterTarget {
public:
    IterTarget() = default;
    IterTarget(const IterTarget&) = delete;
    IterTarget& operator=(const IterTarget&) = delete;
    ~IterTarget();

    void resize(int w, int h);
    void reset();  // releases the texture (call before the GL context goes away)
    void upload(const float* data);  // w*h floats, bottom row first
    GLuint texture() const { return tex_; }
    int width() const { return w_; }
    int height() const { return h_; }

private:
    GLuint tex_ = 0;
    int w_ = 0, h_ = 0;
};

struct ComputeRequest {
    const FractalDef* fractal = nullptr;
    ViewState view;
    int maxIter = 500;
    double bailout2 = 256.0 * 256.0;
    std::array<float, kMaxParams> params{};
    Precision precision = Precision::Float;
    bool syncPerTile = false;  // finish each tile before the next (large exports, avoids TDR)
};

struct ColorParams {
    GLuint palette = 0;
    float density = 1.0f;
    float offset = 0.0f;
    int mapping = 1;  // 0 linear, 1 sqrt, 2 log
    std::array<float, 3> interior{0.0f, 0.0f, 0.0f};
};

class GpuRenderer {
public:
    bool init(std::string& err);
    void shutdown();

    // Fills `target` (already sized) with iteration counts for the request.
    bool compute(const ComputeRequest& req, IterTarget& target, std::string& err);
    // Draws `target` into the currently bound framebuffer at outW x outH.
    void colorize(const IterTarget& target, const ColorParams& cp, int outW, int outH);

    // GPU time of the most recent compute, once the timer query is available.
    std::optional<double> pollComputeMs();

private:
    GLuint program(const FractalDef& f, Precision p, std::string& err);

    std::map<std::string, GLuint> programs_;
    GLuint colorProgram_ = 0;
    GLuint vao_ = 0;
    GLuint timer_ = 0;
    bool timerPending_ = false;
};

} // namespace fv
