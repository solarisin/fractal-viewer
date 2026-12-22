#include "app/App.h"

#include "cpu/CpuRenderer.h"
#include "fractals/FractalDef.h"
#include "perturb/Perturbation.h"
#include "render/GpuRenderer.h"
#include "render/Palette.h"

#include <glad/gl.h>
#include <GLFW/glfw3.h>
#include <imgui.h>
#include <imgui_impl_glfw.h>
#include <imgui_impl_opengl3.h>
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include <stb_image_write.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <string>
#include <vector>

namespace fv {

namespace {

constexpr double kBailout2 = 256.0 * 256.0;  // large bailout keeps smooth coloring accurate

enum class Backend { Gpu = 0, Cpu = 1 };
enum class PrecisionMode { Auto = 0, Float, DoubleFloat, Double, Perturbation, PerturbationFp64 };

// How a GPU frame is computed: direct iteration at some precision, or
// perturbation against a high-precision reference orbit.
enum class Method { Float, DoubleFloat, Double, PerturbFloat, PerturbScaled, PerturbDouble };

const char* methodName(Method m) {
    switch (m) {
    case Method::Float: return "float (fp32)";
    case Method::DoubleFloat: return "double-float (df64)";
    case Method::Double: return "double (fp64)";
    case Method::PerturbFloat: return "perturbation + BLA (fp32 deltas)";
    case Method::PerturbScaled: return "perturbation + BLA (scaled fp32 deltas)";
    case Method::PerturbDouble: return "perturbation + BLA (fp64 deltas)";
    }
    return "?";
}

bool isPerturb(Method m) {
    return m == Method::PerturbFloat || m == Method::PerturbScaled || m == Method::PerturbDouble;
}

Precision toPrecision(Method m) {
    switch (m) {
    case Method::DoubleFloat: return Precision::DoubleFloat;
    case Method::Double: return Precision::Double;
    default: return Precision::Float;
    }
}

// Pixel spacing relative to the magnitude of the numbers being iterated.
double relativePixelSize(const ViewState& v, int h) {
    const double mag = std::max({std::abs(v.centerX.toDouble()), std::abs(v.centerY.toDouble()), v.height, 2.0});
    return v.pixelSize(h) / mag;
}

Method autoDirect(const ViewState& v, int h) {
    const double r = relativePixelSize(v, h);
    if (r > 1e-5) return Method::Float;
    if (r > 1e-13) return Method::DoubleFloat;
    return Method::Double;
}

// Plain fp32 deltas while the pixel spacing stays well inside fp32's exponent
// range; below that, fp32 mantissas with a separate exponent.
Method perturbTier(const ViewState& v, int h) {
    static const bool forceScaled = std::getenv("FV_FORCE_SCALED") != nullptr;  // debugging aid
    return v.pixelSize(h) > 1e-30 && !forceScaled ? Method::PerturbFloat : Method::PerturbScaled;
}

bool precisionExhausted(const ViewState& v, int h, Method m) {
    const double r = relativePixelSize(v, h);
    switch (m) {
    case Method::Float: return r < 1e-6;
    case Method::DoubleFloat: return r < 2e-14;
    case Method::Double: return r < 1e-15;
    case Method::PerturbFloat: return v.pixelSize(h) < 1e-36;
    case Method::PerturbScaled:
    case Method::PerturbDouble: return false;
    }
    return false;
}

int autoIterations(double zoom) {
    const double z = std::log2(std::max(1.0, zoom));
    return std::clamp(static_cast<int>(256 + 64 * std::pow(z, 1.25)), 256, 1000000);
}

std::string timestampedPath() {
    std::time_t t = std::time(nullptr);
    std::tm tm{};
    localtime_s(&tm, &t);
    char buf[64];
    std::strftime(buf, sizeof(buf), "fractal_%Y%m%d_%H%M%S.png", &tm);
    return (std::filesystem::path("exports") / buf).string();
}

class Viewer {
public:
    int run(const AppOptions& opt);

private:
    bool initWindow(int w, int h, bool visible);
    void shutdown();

    const FractalDef& fractal() const { return fractals()[fractalIndex_]; }
    void selectFractal(int index);
    void resetView();
    double zoom() const { return fractal().defaultView.height / view_.height; }
    int iterations() const { return autoIter_ ? autoIterations(zoom()) : maxIter_; }
    Method methodFor(int targetHeight) const;
    bool cpuActive() const { return backend_ == Backend::Cpu && fractal().cpuRow; }
    ColorParams colorParams() const;

    // Computes iterations for the current view into `target` at w x h.
    bool computeInto(IterTarget& target, int w, int h, bool forExport);
    bool exportPng(const std::string& path, int outW, int outH, int ssaa);

    void frame();
    void handleInput(int fbW, int fbH);
    void zoomAt(double fx, double fy, int fbW, int fbH, double factor);
    void drawUi();
    void drawLockMarker();

    int runBench();

    static void onScroll(GLFWwindow* w, double dx, double dy);

    GLFWwindow* window_ = nullptr;
    GpuRenderer gpu_;
    cpu::CpuRenderer cpu_;
    PerturbationEngine perturb_;
    IterTarget screen_;
    std::vector<GLuint> paletteTex_;
    std::vector<float> cpuBuffer_;
    std::string glRenderer_;
    std::string error_;

    // Fractal and view
    int fractalIndex_ = 0;
    ViewState view_;
    std::array<float, kMaxParams> params_{};
    bool autoIter_ = true;
    int maxIter_ = 1000;
    PrecisionMode precisionMode_ = PrecisionMode::Auto;
    Backend backend_ = Backend::Gpu;

    // Color
    int paletteIndex_ = 0;
    float density_ = 1.0f;
    float offset_ = 0.0f;
    int mapping_ = 1;

    // Render
    float renderScale_ = 1.0f;
    bool adaptivePreview_ = true;
    bool vsync_ = true;
    bool showUi_ = true;
    int exportMultiplier_ = 2;
    bool exportSsaa_ = true;
    std::string lastExport_;

    // State
    bool dirty_ = true;
    bool lastWasPreview_ = false;
    bool dragging_ = false;
    double dragX_ = 0, dragY_ = 0;
    double pressX_ = 0, pressY_ = 0;  // where the left button went down
    bool dragMoved_ = false;          // moved past the click threshold: a drag, not a click
    bool zoomLocked_ = false;         // wheel zooms at the view center, not the cursor
    double lastScrollTime_ = -1.0;
    double lastFullMs_ = 0.0;
    double lastComputeMs_ = 0.0;
    bool lastComputeCpu_ = false;
    Method lastMethod_ = Method::Float;
    int lastW_ = 0, lastH_ = 0;
    // Perturbation stats for the panel
    int refLength_ = 0;
    bool refEscaped_ = false;
    double refMs_ = 0, blaMs_ = 0;
    int blaLevels_ = 0;
    int refLimbs_ = 0;
};

// ---- setup --------------------------------------------------------------------

bool Viewer::initWindow(int w, int h, bool visible) {
    glfwSetErrorCallback([](int code, const char* msg) { std::fprintf(stderr, "GLFW error %d: %s\n", code, msg); });
    if (!glfwInit()) return false;
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 4);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 6);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GLFW_TRUE);
    glfwWindowHint(GLFW_SCALE_TO_MONITOR, GLFW_TRUE);
    glfwWindowHint(GLFW_VISIBLE, visible ? GLFW_TRUE : GLFW_FALSE);
    window_ = glfwCreateWindow(w, h, "Fractal Viewer", nullptr, nullptr);
    if (!window_) {
        std::fprintf(stderr, "Could not create an OpenGL 4.6 window.\n");
        return false;
    }
    glfwMakeContextCurrent(window_);
    glfwSetWindowUserPointer(window_, this);
    if (!gladLoadGL(glfwGetProcAddress)) {
        std::fprintf(stderr, "Failed to load OpenGL functions.\n");
        return false;
    }
    glfwSwapInterval(vsync_ ? 1 : 0);
    glRenderer_ = reinterpret_cast<const char*>(glGetString(GL_RENDERER));

    std::string err;
    if (!gpu_.init(err)) {
        std::fprintf(stderr, "Renderer init failed: %s\n", err.c_str());
        return false;
    }
    for (const auto& p : palettes()) paletteTex_.push_back(createPaletteTexture(p));
    selectFractal(0);
    return true;
}

void Viewer::shutdown() {
    if (!paletteTex_.empty()) glDeleteTextures(static_cast<GLsizei>(paletteTex_.size()), paletteTex_.data());
    paletteTex_.clear();
    screen_.reset();
    gpu_.shutdown();
    if (window_) glfwDestroyWindow(window_);
    glfwTerminate();
}

void Viewer::resetView() {
    view_ = fractal().defaultView;
    zoomLocked_ = false;
    dirty_ = true;
}

void Viewer::selectFractal(int index) {
    fractalIndex_ = index;
    resetView();
    params_.fill(0.0f);
    for (size_t i = 0; i < fractal().params.size() && i < params_.size(); ++i)
        params_[i] = fractal().params[i].def;
    dirty_ = true;
}

Method Viewer::methodFor(int targetHeight) const {
    const bool canPerturb = (fractal().perturb != PerturbKind::None);
    switch (precisionMode_) {
    case PrecisionMode::Float: return Method::Float;
    case PrecisionMode::DoubleFloat: return Method::DoubleFloat;
    case PrecisionMode::Double: return Method::Double;
    case PrecisionMode::Perturbation:
        return canPerturb ? perturbTier(view_, targetHeight) : autoDirect(view_, targetHeight);
    case PrecisionMode::PerturbationFp64:
        return canPerturb ? Method::PerturbDouble : autoDirect(view_, targetHeight);
    case PrecisionMode::Auto: break;
    }
    // Direct fp32, then df64 (faster than perturbation while it is exact
    // enough), then perturbation where supported.
    const Method direct = autoDirect(view_, targetHeight);
    if (direct != Method::Double || !canPerturb) return direct;
    return perturbTier(view_, targetHeight);
}

ColorParams Viewer::colorParams() const {
    ColorParams cp;
    cp.palette = paletteTex_[paletteIndex_];
    cp.density = density_;
    cp.offset = offset_;
    cp.mapping = mapping_;
    return cp;
}

// ---- rendering ----------------------------------------------------------------

bool Viewer::computeInto(IterTarget& target, int w, int h, bool forExport) {
    target.resize(w, h);
    lastW_ = w;
    lastH_ = h;
    if (cpuActive()) {
        lastComputeMs_ = cpu_.render(fractal(), view_, w, h, iterations(), kBailout2, params_, cpuBuffer_);
        lastComputeCpu_ = true;
        target.upload(cpuBuffer_.data());
        return true;
    }
    const Method method = methodFor(h);
    lastMethod_ = method;
    lastComputeCpu_ = false;
    std::string err;

    if (isPerturb(method)) {
        const bool dbl = method == Method::PerturbDouble;
        // BLA tolerance matches the precision the deltas are iterated in.
        const double epsilon = dbl ? std::ldexp(1.0, -53) : std::ldexp(1.0, -24);
        const DeltaType delta = dbl ? DeltaType::Double
                                : method == Method::PerturbScaled ? DeltaType::Scaled : DeltaType::Float;
        const auto frame = perturb_.prepare(fractal().perturb, view_, w, h, iterations(), kBailout2, epsilon, params_[0], params_[1]);
        PerturbedRequest req;
        req.ref = frame.ref;
        req.bla = frame.bla;
        req.refVersion = frame.refVersion;
        req.blaVersion = frame.blaVersion;
        req.offsetX = frame.offsetX;
        req.offsetY = frame.offsetY;
        req.pixelSize = view_.pixelSize(h);
        req.maxIter = iterations();
        req.bailout2 = kBailout2;
        req.delta = delta;
        req.syncPerTile = forExport;
        if (frame.refRebuilt) refMs_ = frame.ref->ms;
        if (frame.blaRebuilt) blaMs_ = frame.bla->ms;
        refLength_ = frame.ref->mainLength();
        refEscaped_ = frame.ref->escaped;
        refLimbs_ = frame.ref->cx.limbs();
        blaLevels_ = frame.bla->levels();
        if (!gpu_.computePerturbed(req, target, err)) {
            error_ = err;
            std::fprintf(stderr, "%s\n", err.c_str());
            return false;
        }
        return true;
    }

    ComputeRequest req;
    req.fractal = &fractal();
    req.view = view_;
    req.maxIter = iterations();
    req.bailout2 = kBailout2;
    req.params = params_;
    req.precision = toPrecision(method);
    req.syncPerTile = forExport;
    if (!gpu_.compute(req, target, err)) {
        error_ = err;
        std::fprintf(stderr, "%s\n", err.c_str());
        return false;
    }
    return true;
}

bool Viewer::exportPng(const std::string& path, int outW, int outH, int ssaa) {
    // Keep the iteration buffer under ~256 Mpixel.
    while (ssaa > 1 && double(outW) * outH * ssaa * ssaa > 256e6) --ssaa;
    IterTarget iter;
    if (!computeInto(iter, outW * ssaa, outH * ssaa, true)) return false;

    GLuint tex = 0, fbo = 0;
    glCreateTextures(GL_TEXTURE_2D, 1, &tex);
    glTextureStorage2D(tex, 1, GL_RGBA8, outW, outH);
    glCreateFramebuffers(1, &fbo);
    glNamedFramebufferTexture(fbo, GL_COLOR_ATTACHMENT0, tex, 0);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glViewport(0, 0, outW, outH);
    gpu_.colorize(iter, colorParams(), outW, outH);

    std::vector<unsigned char> pixels(static_cast<size_t>(outW) * outH * 4);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, outW, outH, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glDeleteFramebuffers(1, &fbo);
    glDeleteTextures(1, &tex);

    std::error_code ec;
    if (auto dir = std::filesystem::path(path).parent_path(); !dir.empty())
        std::filesystem::create_directories(dir, ec);
    stbi_flip_vertically_on_write(1);
    if (!stbi_write_png(path.c_str(), outW, outH, 4, pixels.data(), outW * 4)) {
        error_ = "Could not write " + path;
        return false;
    }
    lastExport_ = path;
    return true;
}

// ---- interaction --------------------------------------------------------------

void Viewer::onScroll(GLFWwindow* w, double, double dy) {
    auto* self = static_cast<Viewer*>(glfwGetWindowUserPointer(w));
    if (ImGui::GetIO().WantCaptureMouse || dy == 0.0) return;
    double mx, my;
    glfwGetCursorPos(w, &mx, &my);
    int winW, winH, fbW, fbH;
    glfwGetWindowSize(w, &winW, &winH);
    glfwGetFramebufferSize(w, &fbW, &fbH);
    if (winW <= 0 || winH <= 0 || fbW <= 0 || fbH <= 0) return;
    const bool fine = glfwGetKey(w, GLFW_KEY_LEFT_CONTROL) == GLFW_PRESS;
    const double step = fine ? 1.05 : 1.25;
    const double fx = self->zoomLocked_ ? fbW * 0.5 : mx * fbW / winW;
    const double fy = self->zoomLocked_ ? fbH * 0.5 : my * fbH / winH;
    self->zoomAt(fx, fy, fbW, fbH, std::pow(step, -dy));
    self->lastScrollTime_ = glfwGetTime();
}

// Zooms by `factor` (<1 zooms in) keeping the point under (fx, fy) fixed.
void Viewer::zoomAt(double fx, double fy, int fbW, int fbH, double factor) {
    const double newHeight = std::clamp(view_.height * factor, ViewState::kMinHeight, ViewState::kMaxHeight);
    factor = newHeight / view_.height;
    const double ps = view_.pixelSize(fbH);
    const double ox = (fx - fbW * 0.5) * ps, oy = (fbH * 0.5 - fy) * ps;  // cursor relative to center
    view_.height = newHeight;
    view_.pan(ox * (1.0 - factor), oy * (1.0 - factor));
    dirty_ = true;
}

void Viewer::handleInput(int fbW, int fbH) {
    ImGuiIO& io = ImGui::GetIO();
    double mx, my;
    glfwGetCursorPos(window_, &mx, &my);
    int winW, winH;
    glfwGetWindowSize(window_, &winW, &winH);
    if (winW > 0 && winH > 0) {
        mx *= double(fbW) / winW;
        my *= double(fbH) / winH;
    }

    // Left button: drag pans; a click (released without moving more than a few
    // pixels) centers the view on the clicked point at the same zoom and locks the
    // wheel to it. Dragging keeps the lock, so the target can be nudged while
    // zooming in. Right button: unlock.
    const bool down = glfwGetMouseButton(window_, GLFW_MOUSE_BUTTON_LEFT) == GLFW_PRESS;
    if (down && !dragging_ && !io.WantCaptureMouse) {
        dragging_ = true;
        dragMoved_ = false;
        dragX_ = pressX_ = mx;
        dragY_ = pressY_ = my;
    } else if (!down && dragging_) {
        dragging_ = false;
        if (!dragMoved_) {
            const double ps = view_.pixelSize(fbH);
            view_.pan((pressX_ - fbW * 0.5) * ps, (fbH * 0.5 - pressY_) * ps);
            zoomLocked_ = true;
            dirty_ = true;
        }
    }
    if (!io.WantCaptureMouse && glfwGetMouseButton(window_, GLFW_MOUSE_BUTTON_RIGHT) == GLFW_PRESS) zoomLocked_ = false;
    constexpr double kClickSlop = 4.0;  // framebuffer pixels
    if (dragging_ && !dragMoved_ && std::hypot(mx - pressX_, my - pressY_) > kClickSlop) dragMoved_ = true;
    if (dragging_ && dragMoved_ && (mx != dragX_ || my != dragY_)) {
        const double ps = view_.pixelSize(fbH);
        view_.pan(-(mx - dragX_) * ps, (my - dragY_) * ps);
        dragX_ = mx;
        dragY_ = my;
        dirty_ = true;
    }

    if (!io.WantCaptureKeyboard) {
        if (ImGui::IsKeyPressed(ImGuiKey_R, false)) resetView();
        if (ImGui::IsKeyPressed(ImGuiKey_F1, false)) showUi_ = !showUi_;
        if (ImGui::IsKeyPressed(ImGuiKey_F12, false))
            exportPng(timestampedPath(), fbW * exportMultiplier_, fbH * exportMultiplier_, exportSsaa_ ? 2 : 1);
        if (ImGui::IsKeyPressed(ImGuiKey_Equal, true) || ImGui::IsKeyPressed(ImGuiKey_KeypadAdd, true))
            zoomAt(fbW * 0.5, fbH * 0.5, fbW, fbH, 0.8);
        if (ImGui::IsKeyPressed(ImGuiKey_Minus, true) || ImGui::IsKeyPressed(ImGuiKey_KeypadSubtract, true))
            zoomAt(fbW * 0.5, fbH * 0.5, fbW, fbH, 1.25);
    }
}

// ---- UI -----------------------------------------------------------------------

// Open crosshair at the view center while the zoom is locked. Drawn even when the
// panel is hidden, and hollow so it does not cover the target.
void Viewer::drawLockMarker() {
    if (!zoomLocked_) return;
    const ImVec2 size = ImGui::GetIO().DisplaySize;
    const float cx = size.x * 0.5f, cy = size.y * 0.5f, s = ImGui::GetStyle().FontScaleDpi;
    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    const auto cross = [&](ImU32 color, float width) {
        const float a = 6.0f * s, b = 14.0f * s;
        dl->AddLine(ImVec2(cx - b, cy), ImVec2(cx - a, cy), color, width);
        dl->AddLine(ImVec2(cx + a, cy), ImVec2(cx + b, cy), color, width);
        dl->AddLine(ImVec2(cx, cy - b), ImVec2(cx, cy - a), color, width);
        dl->AddLine(ImVec2(cx, cy + a), ImVec2(cx, cy + b), color, width);
    };
    cross(IM_COL32(0, 0, 0, 200), 4.0f * s);  // outline, visible on light colors
    cross(IM_COL32(255, 255, 255, 230), 2.0f * s);
}

void Viewer::drawUi() {
    if (!showUi_) return;
    ImGui::SetNextWindowPos(ImVec2(12, 12), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(ImVec2(380, 0), ImGuiCond_FirstUseEver);
    ImGui::Begin("Fractal Viewer  (F1 hides)");

    ImGui::TextDisabled("%s", glRenderer_.c_str());

    ImGui::SeparatorText("Fractal");
    if (ImGui::BeginCombo("Type", fractal().name)) {
        for (int i = 0; i < static_cast<int>(fractals().size()); ++i)
            if (ImGui::Selectable(fractals()[i].name, i == fractalIndex_) && i != fractalIndex_) selectFractal(i);
        ImGui::EndCombo();
    }
    for (size_t i = 0; i < fractal().params.size(); ++i) {
        const auto& p = fractal().params[i];
        dirty_ |= ImGui::SliderFloat(p.name, &params_[i], p.min, p.max, "%.5f");
    }

    ImGui::SeparatorText("View");
    const int digits = std::clamp(static_cast<int>(-std::log10(view_.height)) + 6, 16, 400);
    const std::string re = view_.centerX.toString(digits), im = view_.centerY.toString(digits);
    ImGui::TextWrapped("Re %s", re.c_str());
    ImGui::TextWrapped("Im %s", im.c_str());
    ImGui::Text("Zoom %.4g x   (height %.3g)", zoom(), view_.height);
    ImGui::TextUnformatted(zoomLocked_ ? "Zoom locked to center (right-click to unlock)" : "Zoom follows the cursor");
    if (view_.height <= ViewState::kMinHeight * 1.0001)
        ImGui::TextColored(ImVec4(1, 0.6f, 0.2f, 1), "Zoom limit reached (1e-290)");
    if (ImGui::Button("Reset view (R)")) resetView();
    ImGui::SameLine();
    if (ImGui::Button("Copy location")) {
        char h[32];
        std::snprintf(h, sizeof(h), "%.17g", view_.height);
        const std::string loc = "--fractal " + std::string(fractal().id) + " --view " + re + " " + im + " " + h;
        ImGui::SetClipboardText(loc.c_str());
    }
    ImGui::SetItemTooltip("Copies command-line arguments that reopen this view");

    ImGui::SeparatorText("Iteration");
    dirty_ |= ImGui::Checkbox("Auto iterations", &autoIter_);
    if (autoIter_) {
        ImGui::SameLine();
        ImGui::Text("%d", iterations());
    } else {
        dirty_ |= ImGui::SliderInt("Max iterations", &maxIter_, 16, 200000, "%d", ImGuiSliderFlags_Logarithmic);
    }

    const bool hasCpu = fractal().cpuRow != nullptr;
    int backend = static_cast<int>(backend_);
    char cpuLabel[64];
    std::snprintf(cpuLabel, sizeof(cpuLabel), "CPU %s fp64 x%u", cpu::isaName(), cpu_.threads());
    const char* backends[] = {"GPU compute", cpuLabel};
    ImGui::BeginDisabled(!hasCpu);
    if (ImGui::Combo("Backend", &backend, backends, 2)) { backend_ = static_cast<Backend>(backend); dirty_ = true; }
    ImGui::EndDisabled();
    if (!hasCpu) ImGui::TextDisabled("No CPU kernel for this fractal yet");

    if (!cpuActive()) {
        int pm = static_cast<int>(precisionMode_);
        const char* modes[] = {"Auto", "float (fp32)", "double-float (df64)", "double (fp64)", "perturbation + BLA",
                               "perturbation (fp64 deltas)"};
        if (ImGui::Combo("Precision", &pm, modes, 6)) { precisionMode_ = static_cast<PrecisionMode>(pm); dirty_ = true; }
        ImGui::TextWrapped("Using %s", methodName(lastMethod_));
        if (lastH_ > 0 && precisionExhausted(view_, lastH_, lastMethod_))
            ImGui::TextColored(ImVec4(1, 0.6f, 0.2f, 1), (fractal().perturb != PerturbKind::None)
                ? "Precision limit reached: select Auto or perturbation"
                : "Precision limit reached for this fractal");
    } else if (lastH_ > 0 && relativePixelSize(view_, lastH_) < 1e-15) {
        ImGui::TextColored(ImVec4(1, 0.6f, 0.2f, 1), "fp64 precision limit reached");
    }

    ImGui::SeparatorText("Color");
    if (ImGui::BeginCombo("Palette", palettes()[paletteIndex_].name)) {
        for (int i = 0; i < static_cast<int>(palettes().size()); ++i)
            if (ImGui::Selectable(palettes()[i].name, i == paletteIndex_)) paletteIndex_ = i;
        ImGui::EndCombo();
    }
    ImGui::SliderFloat("Density", &density_, 0.05f, 20.0f, "%.3f", ImGuiSliderFlags_Logarithmic);
    ImGui::SliderFloat("Offset", &offset_, 0.0f, 1.0f);
    const char* mappings[] = {"Linear", "Square root", "Logarithmic"};
    ImGui::Combo("Mapping", &mapping_, mappings, 3);

    ImGui::SeparatorText("Render");
    if (ImGui::SliderFloat("Resolution", &renderScale_, 0.25f, 2.0f, "%.2fx")) dirty_ = true;
    ImGui::SetItemTooltip("Above 1x supersamples (anti-aliasing)");
    ImGui::Checkbox("Low-res preview while moving", &adaptivePreview_);
    if (ImGui::Checkbox("VSync", &vsync_)) glfwSwapInterval(vsync_ ? 1 : 0);

    ImGui::SeparatorText("Stats");
    ImGui::Text("%.0f FPS", ImGui::GetIO().Framerate);
    if (!lastComputeCpu_ && isPerturb(lastMethod_)) {
        ImGui::Text("Reference: %d iterations%s, %d bits", refLength_, refEscaped_ ? " (escaped)" : "",
                    (refLimbs_ - 1) * 64);
        ImGui::Text("           %.1f ms   BLA: %d levels, %.1f ms", refMs_, blaLevels_, blaMs_);
    }
    if (lastComputeMs_ > 0) {
        ImGui::Text("%s compute %.2f ms  (%dx%d, %.0f Mpix/s)", lastComputeCpu_ ? "CPU" : "GPU", lastComputeMs_,
                    lastW_, lastH_, lastW_ * double(lastH_) / (lastComputeMs_ * 1000.0));
    }

    ImGui::SeparatorText("Export");
    ImGui::SliderInt("Size multiplier", &exportMultiplier_, 1, 8, "%dx");
    ImGui::Checkbox("2x2 supersampling", &exportSsaa_);
    if (ImGui::Button("Export PNG (F12)")) {
        int fbW, fbH;
        glfwGetFramebufferSize(window_, &fbW, &fbH);
        exportPng(timestampedPath(), fbW * exportMultiplier_, fbH * exportMultiplier_, exportSsaa_ ? 2 : 1);
    }
    if (!lastExport_.empty()) ImGui::TextWrapped("Saved %s", lastExport_.c_str());
    if (!error_.empty()) ImGui::TextColored(ImVec4(1, 0.3f, 0.3f, 1), "%s", error_.c_str());

    ImGui::SeparatorText("Controls");
    ImGui::TextWrapped("Scroll: zoom at cursor (Ctrl = fine)   Drag: pan   Click: center here and lock zoom   Right-click: unlock   +/-: zoom   R: reset   F12: export");
    ImGui::End();
}

// ---- main loop ----------------------------------------------------------------

void Viewer::frame() {
    int fbW, fbH;
    glfwGetFramebufferSize(window_, &fbW, &fbH);
    if (fbW <= 0 || fbH <= 0) {
        glfwWaitEvents();
        return;
    }

    ImGui_ImplOpenGL3_NewFrame();
    ImGui_ImplGlfw_NewFrame();
    ImGui::NewFrame();
    handleInput(fbW, fbH);
    drawUi();
    drawLockMarker();

    const bool interacting = dragging_ || (glfwGetTime() - lastScrollTime_ < 0.2);
    float scale = renderScale_;
    if (adaptivePreview_ && interacting && lastFullMs_ > 12.0) scale = std::min(scale, 0.5f);
    const bool preview = scale < renderScale_;
    const int tw = std::max(1, static_cast<int>(fbW * scale));
    const int th = std::max(1, static_cast<int>(fbH * scale));

    if (dirty_ || tw != screen_.width() || th != screen_.height() || (lastWasPreview_ && !preview)) {
        computeInto(screen_, tw, th, false);
        dirty_ = false;
        lastWasPreview_ = preview;
        if (cpuActive() && !preview) lastFullMs_ = lastComputeMs_;
    }
    if (auto ms = gpu_.pollComputeMs()) {
        lastComputeMs_ = *ms;
        if (!lastWasPreview_) lastFullMs_ = *ms;
    }

    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glViewport(0, 0, fbW, fbH);
    if (screen_.texture()) gpu_.colorize(screen_, colorParams(), fbW, fbH);

    ImGui::Render();
    ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
    glfwSwapBuffers(window_);
}

int Viewer::run(const AppOptions& opt) {
    const bool headless = opt.bench || !opt.exportPath.empty();
    if (!initWindow(opt.width, opt.height, !headless)) {
        shutdown();
        return 1;
    }
    for (int i = 0; i < static_cast<int>(fractals().size()); ++i)
        if (opt.fractal == fractals()[i].id) selectFractal(i);
    for (size_t i = 0; i < opt.params.size() && i < params_.size(); ++i) params_[i] = opt.params[i];
    if (opt.hasView) {
        view_ = ViewState(BigFixed::fromString(opt.centerX), BigFixed::fromString(opt.centerY),
                          std::clamp(opt.viewHeight, ViewState::kMinHeight, ViewState::kMaxHeight));
        view_.ensurePrecision();
    }
    if (opt.precision == "float") precisionMode_ = PrecisionMode::Float;
    if (opt.precision == "df64") precisionMode_ = PrecisionMode::DoubleFloat;
    if (opt.precision == "double") precisionMode_ = PrecisionMode::Double;
    if (opt.precision == "perturbation") precisionMode_ = PrecisionMode::Perturbation;
    if (opt.precision == "perturbation-fp64") precisionMode_ = PrecisionMode::PerturbationFp64;
    if (opt.cpu) backend_ = Backend::Cpu;
    if (opt.iterations > 0) {
        autoIter_ = false;
        maxIter_ = opt.iterations;
    }

    if (opt.bench) {
        int rc = runBench();
        shutdown();
        return rc;
    }
    if (!opt.exportPath.empty()) {
        bool ok = exportPng(opt.exportPath, opt.width, opt.height, 2);
        std::printf("%s %s\n", ok ? "Wrote" : "Failed to write", opt.exportPath.c_str());
        shutdown();
        return ok ? 0 : 1;
    }

    // Our scroll callback is installed first; ImGui chains to it.
    glfwSetScrollCallback(window_, onScroll);
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGui::StyleColorsDark();
    float xs = 1.0f, ys = 1.0f;
    glfwGetWindowContentScale(window_, &xs, &ys);
    ImGuiStyle& style = ImGui::GetStyle();
    style.ScaleAllSizes(xs);
    style.FontScaleDpi = xs;
    style.WindowRounding = 6.0f;
    ImGui::GetStyle().Colors[ImGuiCol_WindowBg].w = 0.85f;
    ImGui_ImplGlfw_InitForOpenGL(window_, true);
    ImGui_ImplOpenGL3_Init("#version 460");

    while (!glfwWindowShouldClose(window_)) {
        glfwPollEvents();
        frame();
    }

    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext();
    shutdown();
    return 0;
}

// ---- benchmark ----------------------------------------------------------------

int Viewer::runBench() {
    struct BenchView {
        const char* name;
        ViewState view;
        int iters;
        bool cpuReference;  // CPU fp64 is only a valid reference while fp64 resolves pixels
        int fractal = 0;    // index into fractals()
        float kx = 0, ky = 0;  // Julia constant
    };
    const double sx = -0.743643887037158704752191506114774, sy = 0.131825904205311970493132056385139;
    const char* kSx = "-0.743643887037158704752191506114774";
    const char* kSy = "0.131825904205311970493132056385139";
    // c = i is a Misiurewicz point: exact in binary and detailed at every depth.
    const BenchView views[] = {
        {"overview", fractals()[0].defaultView, 1000, true},
        {"seahorse 1e-4", {sx, sy, 1e-4}, 3000, true},
        {"seahorse 1e-9", {sx, sy, 1e-9}, 8000, true},
        {"seahorse 1e-11", {sx, sy, 1e-11}, 12000, true},
        {"seahorse 1e-25", {BigFixed::fromString(kSx), BigFixed::fromString(kSy), 1e-25}, 20000, false},
        {"seahorse 1e-31", {BigFixed::fromString(kSx), BigFixed::fromString(kSy), 1e-31}, 20000, false},
        {"c=i 1e-30", {0.0, 1.0, 1e-30}, 20000, false},
        {"c=i 1e-100", {0.0, 1.0, 1e-100}, 50000, false},
        {"c=i 1e-250", {0.0, 1.0, 1e-250}, 100000, false},
        // Julia set for k = i: the critical point 0 is preperiodic, so it lies on the
        // Julia set and shows detail at every depth.
        {"julia i 1e-30", {0.0, 0.0, 1e-30}, 20000, false, 1, 0.0f, 1.0f},
        {"julia i 1e-100", {0.0, 0.0, 1e-100}, 50000, false, 1, 0.0f, 1.0f},
        {"julia i 1e-250", {0.0, 0.0, 1e-250}, 100000, false, 1, 0.0f, 1.0f},
        {"gasket", fractals()[3].defaultView, 1000, false, 3},
        {"gasket 1e-10", {0.35496449444422395, 0.83488085400956669, 1e-10}, 5000, false, 3},
    };
    constexpr int W = 1920, H = 1080, kRuns = 5;

    std::printf("GPU: %s\nCPU: %s fp64, %u threads\nResolution %dx%d, median of %d runs\n\n", glRenderer_.c_str(),
                cpu::isaName(), cpu_.threads(), W, H, kRuns);
    std::printf("%-15s %-34s %9s %8s %10s\n", "view", "method", "ms", "Mpix/s", "agree CPU");

    selectFractal(0);
    backend_ = Backend::Gpu;
    IterTarget target;
    std::vector<float> gpuOut(static_cast<size_t>(W) * H), cpuRef;
    auto median = [](std::vector<double> v) { std::sort(v.begin(), v.end()); return v[v.size() / 2]; };

    for (const auto& bv : views) {
        selectFractal(bv.fractal);
        if (fractals()[bv.fractal].perturb == PerturbKind::Julia) {
            params_[0] = bv.kx;
            params_[1] = bv.ky;
        }
        view_ = bv.view;
        autoIter_ = false;
        maxIter_ = bv.iters;

        if (bv.cpuReference) {
            std::vector<double> cpuTimes;
            for (int r = 0; r < kRuns; ++r)
                cpuTimes.push_back(cpu_.render(fractal(), view_, W, H, maxIter_, kBailout2, params_, cpuRef));
            const double cms = median(cpuTimes);
            char label[64];
            std::snprintf(label, sizeof(label), "CPU %s fp64", cpu::isaName());
            std::printf("%-15s %-34s %9.2f %8.0f %10s\n", bv.name, label, cms, W * double(H) / (cms * 1000), "ref");
        }

        std::vector<PrecisionMode> modes = {PrecisionMode::Perturbation, PrecisionMode::PerturbationFp64};
        if (fractal().perturb == PerturbKind::None)
            modes = {PrecisionMode::Float, PrecisionMode::DoubleFloat, PrecisionMode::Double};
        else if (bv.cpuReference)
            modes = {PrecisionMode::Float, PrecisionMode::DoubleFloat, PrecisionMode::Double, PrecisionMode::Perturbation};

        for (PrecisionMode pm : modes) {
            precisionMode_ = pm;
            perturb_.invalidate();
            auto timedRun = [&]() -> double {
                glFinish();
                auto t0 = std::chrono::steady_clock::now();
                if (!computeInto(target, W, H, false)) return -1.0;
                glFinish();
                gpu_.pollComputeMs();
                return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
            };
            // The first run builds the reference orbit; then warm up for >= 300 ms
            // so shader compiles and GPU clock ramp-up are excluded.
            if (timedRun() < 0) return 1;
            for (double spent = 0; spent < 300.0;) {
                double ms = timedRun();
                if (ms < 0) return 1;
                spent += ms;
            }
            std::vector<double> times;
            for (int r = 0; r < kRuns; ++r) times.push_back(timedRun());
            const double gms = median(times);

            char agree[32] = "-";
            if (bv.cpuReference) {
                glGetTextureImage(target.texture(), 0, GL_RED, GL_FLOAT, static_cast<GLsizei>(gpuOut.size() * 4),
                                  gpuOut.data());
                size_t match = 0;
                for (size_t i = 0; i < gpuOut.size(); ++i) {
                    const float a = gpuOut[i], b = cpuRef[i];
                    // Orbits are chaotic, so last-bit differences grow with depth; count
                    // pixels with the same class and a close smooth iteration count.
                    if ((a < 0) == (b < 0) && (a < 0 || std::abs(a - b) <= std::max(0.5f, 0.01f * b))) ++match;
                }
                std::snprintf(agree, sizeof(agree), "%.2f%%", 100.0 * match / gpuOut.size());
            }
            std::printf("%-15s %-34s %9.2f %8.0f %10s\n", bv.name, methodName(lastMethod_), gms,
                        W * double(H) / (gms * 1000), agree);
            if (isPerturb(lastMethod_))
                std::printf("%-15s   reference %d iters, %d bits, %.1f ms; BLA %d levels, %.1f ms\n", "", refLength_,
                            (refLimbs_ - 1) * 64, refMs_, blaLevels_, blaMs_);
        }
        std::printf("\n");
    }
    return 0;
}

} // namespace

int runApp(const AppOptions& options) {
    Viewer viewer;
    return viewer.run(options);
}

} // namespace fv
