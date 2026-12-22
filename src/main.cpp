#include "app/App.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

extern "C" {
// Ask hybrid-graphics laptops (NVIDIA Optimus / AMD PowerXpress) to run this
// process on the discrete GPU instead of the integrated one.
__declspec(dllexport) unsigned long NvOptimusEnablement = 1;
__declspec(dllexport) int AmdPowerXpressRequestHighPerformance = 1;
}

// Release builds use the GUI subsystem; reconnect stdout for command-line modes.
static void attachConsoleIfNeeded() {
    HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
    if (out && out != INVALID_HANDLE_VALUE && GetFileType(out) != FILE_TYPE_UNKNOWN) return;  // redirected
    if (AttachConsole(ATTACH_PARENT_PROCESS)) {
        std::freopen("CONOUT$", "w", stdout);
        std::freopen("CONOUT$", "w", stderr);
    }
}
#else
static void attachConsoleIfNeeded() {}
#endif

static void printUsage() {
    std::printf(
        "fractal-viewer [options]\n"
        "  --bench               print GPU/CPU timings for a set of reference views and exit\n"
        "  --export <file.png>   render the view to a PNG (2x2 supersampled) and exit\n"
        "  --size <W>x<H>        window or export size (default 1600x900)\n"
        "  --fractal <id>        mandelbrot | julia | burning_ship | apollonian\n"
        "  --view <re> <im> <h>  start at center re+im*i with visible height h\n"
        "  --params <a,b,...>    fractal parameters, e.g. the Julia constant: --params -0.8,0.156\n"
        "  --precision <p>       auto | float | df64 | double | perturbation | perturbation-fp64\n"
        "  --cpu                 use the SIMD CPU backend where available\n"
        "  --iterations <n>      fixed iteration limit (default: automatic)\n");
}

int main(int argc, char** argv) {
    fv::AppOptions opt;
    bool cli = false;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--bench") {
            opt.bench = cli = true;
        } else if (a == "--export" && i + 1 < argc) {
            opt.exportPath = argv[++i];
            cli = true;
        } else if (a == "--size" && i + 1 < argc) {
            if (std::sscanf(argv[++i], "%dx%d", &opt.width, &opt.height) != 2 || opt.width <= 0 || opt.height <= 0) {
                attachConsoleIfNeeded();
                printUsage();
                return 2;
            }
        } else if (a == "--fractal" && i + 1 < argc) {
            opt.fractal = argv[++i];
        } else if (a == "--view" && i + 3 < argc) {
            opt.hasView = true;
            opt.centerX = argv[++i];
            opt.centerY = argv[++i];
            opt.viewHeight = std::strtod(argv[++i], nullptr);
        } else if (a == "--params" && i + 1 < argc) {
            for (const char* p = argv[++i]; *p;) {
                char* end = nullptr;
                opt.params.push_back(static_cast<float>(std::strtod(p, &end)));
                if (end == p) break;
                p = *end == ',' ? end + 1 : end;
            }
        } else if (a == "--precision" && i + 1 < argc) {
            opt.precision = argv[++i];
        } else if (a == "--cpu") {
            opt.cpu = true;
        } else if (a == "--iterations" && i + 1 < argc) {
            opt.iterations = std::atoi(argv[++i]);
        } else {
            attachConsoleIfNeeded();
            printUsage();
            return a == "--help" || a == "-h" ? 0 : 2;
        }
    }
    if (cli) attachConsoleIfNeeded();
    int rc = fv::runApp(opt);
    std::fflush(stdout);
    return rc;
}
