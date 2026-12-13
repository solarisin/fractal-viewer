#include "render/GpuRenderer.h"

#include "render/EmbeddedShaders.h"
#include "render/GlUtil.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace fv {

namespace {

constexpr int kTileDirect = 1024;   // pixels per dispatch side, direct kernels
constexpr int kTilePerturb = 256;   // smaller for perturbation: deep frames can be slow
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
    if (refBuf_) glDeleteBuffers(1, &refBuf_);
    if (blaBuf_) glDeleteBuffers(1, &blaBuf_);
    refBuf_ = blaBuf_ = 0;
    refUploaded_ = blaUploaded_ = 0;
    uploadedTier_ = -1;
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

void GpuRenderer::dispatchTiles(GLuint prog, int w, int h, int tile, bool syncPerTile) {
    const bool timed = !timerPending_;
    if (timed) glBeginQuery(GL_TIME_ELAPSED, timer_);

    // Several smaller dispatches keep each GPU submission short, so a slow
    // (deep, high-iteration) frame cannot trip the Windows GPU watchdog.
    const GLint tileLoc = glGetUniformLocation(prog, "u_tileOffset");
    for (int ty = 0; ty < h; ty += tile) {
        for (int tx = 0; tx < w; tx += tile) {
            const int tw = std::min(tile, w - tx), th = std::min(tile, h - ty);
            glUniform2i(tileLoc, tx, ty);
            glDispatchCompute((tw + kLocalSize - 1) / kLocalSize, (th + kLocalSize - 1) / kLocalSize, 1);
            if (syncPerTile) glFinish();
            else glFlush();
        }
    }

    if (timed) {
        glEndQuery(GL_TIME_ELAPSED);
        timerPending_ = true;
    }
    glMemoryBarrier(GL_TEXTURE_FETCH_BARRIER_BIT | GL_SHADER_IMAGE_ACCESS_BARRIER_BIT);
}

bool GpuRenderer::compute(const ComputeRequest& req, IterTarget& target, std::string& err) {
    GLuint prog = program(*req.fractal, req.precision, err);
    if (!prog) return false;

    const int w = target.width(), h = target.height();
    glUseProgram(prog);
    glUniform2i(glGetUniformLocation(prog, "u_size"), w, h);
    glUniform2d(glGetUniformLocation(prog, "u_center"), req.view.centerX.toDouble(), req.view.centerY.toDouble());
    glUniform1d(glGetUniformLocation(prog, "u_pixelSize"), req.view.pixelSize(h));
    glUniform1i(glGetUniformLocation(prog, "u_maxIter"), req.maxIter);
    glUniform1f(glGetUniformLocation(prog, "u_bailout2"), static_cast<float>(req.bailout2));
    glUniform1fv(glGetUniformLocation(prog, "u_params"), kMaxParams, req.params.data());
    glBindImageTexture(0, target.texture(), 0, GL_FALSE, 0, GL_WRITE_ONLY, GL_R32F);
    dispatchTiles(prog, w, h, kTileDirect, req.syncPerTile);
    return true;
}

GLuint GpuRenderer::perturbProgram(bool doubleDelta, std::string& err) {
    const std::string key = doubleDelta ? "perturb/double" : "perturb/float";
    if (auto it = programs_.find(key); it != programs_.end()) return it->second;
    std::string src(shaders::get("perturb_mandelbrot.comp"));
    replaceOnce(src, "//@DEFINES@", doubleDelta ? "#define DELTA_DOUBLE" : "");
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

void GpuRenderer::uploadPerturbData(const PerturbedRequest& req) {
    const int tier = req.doubleDelta ? 1 : 0;
    if (!refBuf_) glCreateBuffers(1, &refBuf_);
    if (!blaBuf_) glCreateBuffers(1, &blaBuf_);

    auto upload = [&](GLuint buf, const std::vector<double>& src, bool isBla) {
        if (src.empty()) {
            const double zero[6] = {};
            glNamedBufferData(buf, sizeof(zero), zero, GL_STATIC_DRAW);
            return;
        }
        if (req.doubleDelta) {
            glNamedBufferData(buf, static_cast<GLsizeiptr>(src.size() * sizeof(double)), src.data(), GL_STATIC_DRAW);
            return;
        }
        std::vector<float> f(src.size());
        for (size_t i = 0; i < src.size(); ++i) f[i] = static_cast<float>(src[i]);
        if (isBla) {
            // An entry whose coefficients overflow fp32 must never be used.
            for (size_t e = 0; e + 4 < f.size(); e += 5)
                for (int c = 0; c < 4; ++c)
                    if (!std::isfinite(f[e + c])) f[e + 4] = 0.0f;
        }
        glNamedBufferData(buf, static_cast<GLsizeiptr>(f.size() * sizeof(float)), f.data(), GL_STATIC_DRAW);
    };

    if (refUploaded_ != req.refVersion || uploadedTier_ != tier) {
        upload(refBuf_, req.ref->z, false);
        refUploaded_ = req.refVersion;
    }
    if (blaUploaded_ != req.blaVersion || uploadedTier_ != tier) {
        upload(blaBuf_, req.bla->data, true);
        blaUploaded_ = req.blaVersion;
    }
    uploadedTier_ = tier;
}

bool GpuRenderer::computePerturbed(const PerturbedRequest& req, IterTarget& target, std::string& err) {
    GLuint prog = perturbProgram(req.doubleDelta, err);
    if (!prog) return false;
    uploadPerturbData(req);

    const int w = target.width(), h = target.height();
    const BlaTable& bla = *req.bla;
    int offsets[32] = {}, counts[32] = {};
    const int levels = std::min(bla.levels(), 32);
    for (int k = 0; k < levels; ++k) {
        offsets[k] = bla.levelOffset[k];
        counts[k] = bla.levelCount[k];
    }

    glUseProgram(prog);
    glUniform2i(glGetUniformLocation(prog, "u_size"), w, h);
    glUniform2d(glGetUniformLocation(prog, "u_refOffset"), req.offsetX, req.offsetY);
    glUniform1d(glGetUniformLocation(prog, "u_pixelSize"), req.pixelSize);
    glUniform1i(glGetUniformLocation(prog, "u_refCount"), req.ref->count());
    glUniform1i(glGetUniformLocation(prog, "u_maxIter"), req.maxIter);
    glUniform1f(glGetUniformLocation(prog, "u_bailout2"), static_cast<float>(req.bailout2));
    static const bool noBla = std::getenv("FV_NO_BLA") != nullptr;  // debugging aid
    glUniform1i(glGetUniformLocation(prog, "u_blaLevels"), noBla ? 0 : levels);
    glUniform1iv(glGetUniformLocation(prog, "u_blaOffset"), 32, offsets);
    glUniform1iv(glGetUniformLocation(prog, "u_blaCount"), 32, counts);
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 1, refBuf_);
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 2, blaBuf_);
    glBindImageTexture(0, target.texture(), 0, GL_FALSE, 0, GL_WRITE_ONLY, GL_R32F);
    dispatchTiles(prog, w, h, kTilePerturb, req.syncPerTile);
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
