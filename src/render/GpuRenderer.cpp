#include "render/GpuRenderer.h"

#include "render/EmbeddedShaders.h"
#include "render/GlUtil.h"

#include <algorithm>

namespace fv {

namespace {

constexpr int kTile = 1024;      // pixels per dispatch side
constexpr int kLocalSize = 16;   // must match escape_time.comp

const char* precisionFile(Precision p) {
    switch (p) {
    case Precision::Float: return "precision/float.glsl";
    case Precision::DoubleFloat: return "precision/df64.glsl";
    case Precision::Double: return "precision/double.glsl";
    }
    return "precision/float.glsl";
}

void replaceOnce(std::string& s, std::string_view what, std::string_view with) {
    auto pos = s.find(what);
    if (pos != std::string::npos) s.replace(pos, what.size(), with);
}

} // namespace

const char* precisionName(Precision p) {
    switch (p) {
    case Precision::Float: return "float (fp32)";
    case Precision::DoubleFloat: return "double-float (df64)";
    case Precision::Double: return "double (fp64)";
    }
    return "?";
}

// ---- IterTarget ---------------------------------------------------------------

IterTarget::~IterTarget() { reset(); }

void IterTarget::reset() {
    if (tex_) glDeleteTextures(1, &tex_);
    tex_ = 0;
    w_ = h_ = 0;
}

void IterTarget::resize(int w, int h) {
    if (w == w_ && h == h_ && tex_) return;
    if (tex_) glDeleteTextures(1, &tex_);
    w_ = w;
    h_ = h;
    glCreateTextures(GL_TEXTURE_2D, 1, &tex_);
    glTextureStorage2D(tex_, 1, GL_R32F, w, h);
    glTextureParameteri(tex_, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTextureParameteri(tex_, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTextureParameteri(tex_, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTextureParameteri(tex_, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
}

void IterTarget::upload(const float* data) {
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glTextureSubImage2D(tex_, 0, 0, 0, w_, h_, GL_RED, GL_FLOAT, data);
}

// ---- GpuRenderer --------------------------------------------------------------

bool GpuRenderer::init(std::string& err) {
    std::string log;
    GLuint vs = gl::compileShader(GL_VERTEX_SHADER, std::string(shaders::get("colorize.vert")), log);
    if (!vs) { err = "colorize.vert: " + log; return false; }
    GLuint fs = gl::compileShader(GL_FRAGMENT_SHADER, std::string(shaders::get("colorize.frag")), log);
    if (!fs) { glDeleteShader(vs); err = "colorize.frag: " + log; return false; }
    colorProgram_ = gl::linkProgram({vs, fs}, log);
    if (!colorProgram_) { err = "colorize link: " + log; return false; }

    glCreateVertexArrays(1, &vao_);
    glCreateQueries(GL_TIME_ELAPSED, 1, &timer_);
    return true;
}

void GpuRenderer::shutdown() {
    for (auto& [key, prog] : programs_) glDeleteProgram(prog);
    programs_.clear();
    if (colorProgram_) glDeleteProgram(colorProgram_);
    if (vao_) glDeleteVertexArrays(1, &vao_);
    if (timer_) glDeleteQueries(1, &timer_);
    colorProgram_ = vao_ = timer_ = 0;
}

GLuint GpuRenderer::program(const FractalDef& f, Precision p, std::string& err) {
    std::string key = std::string(f.id) + "/" + precisionFile(p);
    if (auto it = programs_.find(key); it != programs_.end()) return it->second;

    std::string src(shaders::get("escape_time.comp"));
    replaceOnce(src, "//@PRECISION@", shaders::get(precisionFile(p)));
    replaceOnce(src, "//@FRACTAL@", shaders::get(f.shaderPath));

    std::string log;
    GLuint cs = gl::compileShader(GL_COMPUTE_SHADER, src, log);
    GLuint prog = cs ? gl::linkProgram({cs}, log) : 0;
    if (!prog) {
        err = key + ": " + log;
        return 0;
    }
    programs_[key] = prog;
    return prog;
}

bool GpuRenderer::compute(const ComputeRequest& req, IterTarget& target, std::string& err) {
    GLuint prog = program(*req.fractal, req.precision, err);
    if (!prog) return false;

    const int w = target.width(), h = target.height();
    glUseProgram(prog);
    glUniform2i(glGetUniformLocation(prog, "u_size"), w, h);
    glUniform2d(glGetUniformLocation(prog, "u_center"), req.view.centerX, req.view.centerY);
    glUniform1d(glGetUniformLocation(prog, "u_pixelSize"), req.view.pixelSize(h));
    glUniform1i(glGetUniformLocation(prog, "u_maxIter"), req.maxIter);
    glUniform1f(glGetUniformLocation(prog, "u_bailout2"), static_cast<float>(req.bailout2));
    glUniform1fv(glGetUniformLocation(prog, "u_params"), kMaxParams, req.params.data());
    glBindImageTexture(0, target.texture(), 0, GL_FALSE, 0, GL_WRITE_ONLY, GL_R32F);

    const bool timed = !timerPending_;
    if (timed) glBeginQuery(GL_TIME_ELAPSED, timer_);

    const GLint tileLoc = glGetUniformLocation(prog, "u_tileOffset");
    for (int ty = 0; ty < h; ty += kTile) {
        for (int tx = 0; tx < w; tx += kTile) {
            const int tw = std::min(kTile, w - tx), th = std::min(kTile, h - ty);
            glUniform2i(tileLoc, tx, ty);
            glDispatchCompute((tw + kLocalSize - 1) / kLocalSize, (th + kLocalSize - 1) / kLocalSize, 1);
            if (req.syncPerTile) glFinish();
        }
    }

    if (timed) {
        glEndQuery(GL_TIME_ELAPSED);
        timerPending_ = true;
    }
    glMemoryBarrier(GL_TEXTURE_FETCH_BARRIER_BIT | GL_SHADER_IMAGE_ACCESS_BARRIER_BIT);
    return true;
}

std::optional<double> GpuRenderer::pollComputeMs() {
    if (!timerPending_) return std::nullopt;
    GLint available = 0;
    glGetQueryObjectiv(timer_, GL_QUERY_RESULT_AVAILABLE, &available);
    if (!available) return std::nullopt;
    GLuint64 ns = 0;
    glGetQueryObjectui64v(timer_, GL_QUERY_RESULT, &ns);
    timerPending_ = false;
    return static_cast<double>(ns) * 1e-6;
}

void GpuRenderer::colorize(const IterTarget& target, const ColorParams& cp, int outW, int outH) {
    glDisable(GL_BLEND);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_SCISSOR_TEST);
    glUseProgram(colorProgram_);
    glBindTextureUnit(0, target.texture());
    glBindTextureUnit(1, cp.palette);
    glUniform1i(glGetUniformLocation(colorProgram_, "u_iter"), 0);
    glUniform1i(glGetUniformLocation(colorProgram_, "u_palette"), 1);
    glUniform2f(glGetUniformLocation(colorProgram_, "u_texPerPixel"),
                static_cast<float>(target.width()) / outW, static_cast<float>(target.height()) / outH);
    glUniform1f(glGetUniformLocation(colorProgram_, "u_density"), cp.density);
    glUniform1f(glGetUniformLocation(colorProgram_, "u_offset"), cp.offset);
    glUniform1i(glGetUniformLocation(colorProgram_, "u_mapping"), cp.mapping);
    glUniform3fv(glGetUniformLocation(colorProgram_, "u_interior"), 1, cp.interior.data());
    glBindVertexArray(vao_);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glBindVertexArray(0);
}

} // namespace fv
