#include "app/App.h"

#include "cpu/CpuRenderer.h"
#include "fractals/FractalDef.h"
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
#include <ctime>
#include <filesystem>
#include <string>
#include <vector>

namespace fv {

namespace {

constexpr double kBailout2 = 256.0 * 256.0;  // large bailout keeps smooth coloring accurate

enum class Backend { Gpu = 0, Cpu = 1 };
enum class PrecisionMode { Auto = 0, Float, DoubleFloat, Double };

// Pixel spacing relative to the magnitude of the numbers being iterated.
double relativePixelSize(const ViewState& v, int h) {
    const double mag = std::max({std::abs(v.centerX), std::abs(v.centerY), v.height, 2.0});
    return v.pixelSize(h) / mag;
}

Precision autoPrecision(const ViewState& v, int h) {
    const double r = relativePixelSize(v, h);
    if (r > 1e-5) return Precision::Float;
    if (r > 1e-13) return Precision::DoubleFloat;
    return Precision::Double;
}

bool precisionExhausted(const ViewState& v, int h, Precision p) {
    const double r = relativePixelSize(v, h);
    switch (p) {
    case Precision::Float: return r < 1e-6;
    case Precision::DoubleFloat: return r < 2e-14;
    case Precision::Double: return r < 1e-15;
    }
    return false;
}

int autoIterations(double zoom) {
    const double z = std::log2(std::max(1.0, zoom));
    return std::clamp(static_cast<int>(256 + 64 * std::pow(z, 1.25)), 256, 200000);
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
    double zoom() const { return fractal().defaultView.height / view_.height; }
    int iterations() const { return autoIter_ ? autoIterations(zoom()) : maxIter_; }
    Precision precisionFor(int targetHeight) const;
    bool cpuActive() const { return backend_ == Backend::Cpu && fractal().cpuRow; }
    ColorParams colorParams() const;

    // Computes iterations for the current view into `target` at w x h.
    bool computeInto(IterTarget& target, int w, int h, bool forExport);
    bool exportPng(const std::string& path, int outW, int outH, int ssaa);

    void frame();
    void handleInput(int fbW, int fbH);
    void zoomAt(double fx, double fy, int fbW, int fbH, double factor);
    void drawUi();

    int runBench();

    static void onScroll(GLFWwindow* w, double dx, double dy);

    GLFWwindow* window_ = nullptr;
    GpuRenderer gpu_;
    cpu::CpuRenderer cpu_;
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
    double lastScrollTime_ = -1.0;
    double lastFullMs_ = 0.0;
    double lastComputeMs_ = 0.0;
    bool lastComputeCpu_ = false;
    Precision lastPrecision_ = Precision::Float;
    int lastW_ = 0, lastH_ = 0;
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

void Viewer::selectFractal(int index) {
    fractalIndex_ = index;
    view_ = fractal().defaultView;
    params_.fill(0.0f);
    for (size_t i = 0; i < fractal().params.size() && i < params_.size(); ++i)
        params_[i] = fractal().params[i].def;
    dirty_ = true;
}

Precision Viewer::precisionFor(int targetHeight) const {
    switch (precisionMode_) {
    case PrecisionMode::Float: return Precision::Float;
    case PrecisionMode::DoubleFloat: return Precision::DoubleFloat;
    case PrecisionMode::Double: return Precision::Double;
    case PrecisionMode::Auto: break;
    }
    return autoPrecision(view_, targetHeight);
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
    ComputeRequest req;
    req.fractal = &fractal();
    req.view = view_;
    req.maxIter = iterations();
    req.bailout2 = kBailout2;
    req.params = params_;
    req.precision = precisionFor(h);
    req.syncPerTile = forExport;
    lastPrecision_ = req.precision;
    lastComputeCpu_ = false;
    std::string err;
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
    self->zoomAt(mx * fbW / winW, my * fbH / winH, fbW, fbH, std::pow(step, -dy));
    self->lastScrollTime_ = glfwGetTime();
}

// Zooms by `factor` (<1 zooms in) keeping the point under (fx, fy) fixed.
void Viewer::zoomAt(double fx, double fy, int fbW, int fbH, double factor) {
    const double ps = view_.pixelSize(fbH);
    const double wx = view_.centerX + (fx - fbW * 0.5) * ps;
    const double wy = view_.centerY + (fbH * 0.5 - fy) * ps;
    view_.height *= factor;
    view_.centerX = wx + (view_.centerX - wx) * factor;
    view_.centerY = wy + (view_.centerY - wy) * factor;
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

    const bool down = glfwGetMouseButton(window_, GLFW_MOUSE_BUTTON_LEFT) == GLFW_PRESS;
    if (down && !dragging_ && !io.WantCaptureMouse) {
        dragging_ = true;
        dragX_ = mx;
        dragY_ = my;
    } else if (!down) {
        dragging_ = false;
    }
    if (dragging_ && (mx != dragX_ || my != dragY_)) {
        const double ps = view_.pixelSize(fbH);
        view_.centerX -= (mx - dragX_) * ps;
        view_.centerY += (my - dragY_) * ps;
        dragX_ = mx;
        dragY_ = my;
        dirty_ = true;
    }

    if (!io.WantCaptureKeyboard) {
        if (ImGui::IsKeyPressed(ImGuiKey_R, false)) { view_ = fractal().defaultView; dirty_ = true; }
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
    ImGui::Text("Center  %.17g", view_.centerX);
    ImGui::Text("        %+.17gi", view_.centerY);
    ImGui::Text("Zoom    %.4g x", zoom());
    if (ImGui::Button("Reset view (R)")) { view_ = fractal().defaultView; dirty_ = true; }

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
        const char* modes[] = {"Auto", "float (fp32)", "double-float (df64)", "double (fp64)"};
        if (ImGui::Combo("Precision", &pm, modes, 4)) { precisionMode_ = static_cast<PrecisionMode>(pm); dirty_ = true; }
        ImGui::Text("Using %s", precisionName(lastPrecision_));
        if (lastH_ > 0 && precisionExhausted(view_, lastH_, lastPrecision_))
            ImGui::TextColored(ImVec4(1, 0.6f, 0.2f, 1), "Precision limit reached: deep zoom needs perturbation");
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
    ImGui::TextWrapped("Scroll: zoom at cursor (Ctrl = fine)   Drag: pan   +/-: zoom   R: reset   F12: export");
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
    if (opt.hasView) view_ = {opt.centerX, opt.centerY, opt.viewHeight};
    if (opt.precision == "float") precisionMode_ = PrecisionMode::Float;
    if (opt.precision == "df64") precisionMode_ = PrecisionMode::DoubleFloat;
    if (opt.precision == "double") precisionMode_ = PrecisionMode::Double;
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
    };
    const double sx = -0.743643887037158704752191506114774, sy = 0.131825904205311970493132056385139;
    const BenchView views[] = {
        {"overview", fractals()[0].defaultView, 1000},
        {"seahorse 1e-4", {sx, sy, 1e-4}, 3000},
        {"seahorse 1e-9", {sx, sy, 1e-9}, 8000},
        {"seahorse 1e-11", {sx, sy, 1e-11}, 12000},
    };
    constexpr int W = 1920, H = 1080, kRuns = 5;

    std::printf("GPU: %s\nCPU: %s fp64, %u threads\nResolution %dx%d, median of %d runs\n\n", glRenderer_.c_str(),
                cpu::isaName(), cpu_.threads(), W, H, kRuns);
    std::printf("%-16s %-20s %10s %10s %12s\n", "view", "backend", "ms", "Mpix/s", "agree CPU");

    selectFractal(0);
    backend_ = Backend::Gpu;
    IterTarget target;
    std::vector<float> gpuOut(static_cast<size_t>(W) * H), cpuRef;
    auto median = [](std::vector<double> v) { std::sort(v.begin(), v.end()); return v[v.size() / 2]; };

    for (const auto& bv : views) {
        view_ = bv.view;
        autoIter_ = false;
        maxIter_ = bv.iters;

        // CPU reference (fp64).
        std::vector<double> cpuTimes;
        for (int r = 0; r < kRuns; ++r)
            cpuTimes.push_back(cpu_.render(fractal(), view_, W, H, maxIter_, kBailout2, params_, cpuRef));
        double cms = median(cpuTimes);
        char label[64];
        std::snprintf(label, sizeof(label), "CPU %s", cpu::isaName());
        std::printf("%-16s %-20s %10.2f %10.0f %12s\n", bv.name, label, cms, W * double(H) / (cms * 1000), "ref");

        for (PrecisionMode pm : {PrecisionMode::Float, PrecisionMode::DoubleFloat, PrecisionMode::Double}) {
            precisionMode_ = pm;
            auto timedRun = [&]() -> double {
                glFinish();
                auto t0 = std::chrono::steady_clock::now();
                if (!computeInto(target, W, H, false)) return -1.0;
                glFinish();
                gpu_.pollComputeMs();
                return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
            };
            // Warm up (shader compile, GPU clocks ramping out of idle) for >= 300 ms.
            for (double spent = 0; spent < 300.0;) {
                double ms = timedRun();
                if (ms < 0) return 1;
                spent += ms;
            }
            std::vector<double> times;
            for (int r = 0; r < kRuns; ++r) times.push_back(timedRun());
            glGetTextureImage(target.texture(), 0, GL_RED, GL_FLOAT, static_cast<GLsizei>(gpuOut.size() * 4),
                              gpuOut.data());
            size_t match = 0;
            for (size_t i = 0; i < gpuOut.size(); ++i) {
                const float a = gpuOut[i], b = cpuRef[i];
                // Orbits are chaotic, so last-bit differences between FMA orderings grow
                // with depth; count pixels with the same class and a close smooth count.
                if ((a < 0) == (b < 0) && (a < 0 || std::abs(a - b) <= std::max(0.5f, 0.01f * b))) ++match;
            }
            double gms = median(times);
            char pct[32];
            std::snprintf(pct, sizeof(pct), "%.2f%%", 100.0 * match / gpuOut.size());
            std::printf("%-16s %-20s %10.2f %10.0f %12s\n", bv.name, precisionName(lastPrecision_), gms,
                        W * double(H) / (gms * 1000), pct);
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
