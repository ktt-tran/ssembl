// ssembl-gui: desktop app entry point (Dear ImGui docking + ImPlot on GLFW / OpenGL 3.3).
//
// Usage: ssembl-gui [--data DIR] [--screenshot out.ppm] [--frames N] [--focus WINDOW] [--open optimizer|prices]
//                   [--size WxH]
// --screenshot renders N frames with the presets loaded, saves the window as a binary PPM and exits.
// It exists for documentation and CI smoke tests (run under Xvfb on Linux).

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

#include <imgui.h>
#include <imgui_impl_glfw.h>
#include <imgui_impl_opengl3.h>
#include <implot.h>

#if defined(__APPLE__)
#define GL_SILENCE_DEPRECATION
#endif
#include <GLFW/glfw3.h>  // also brings in the platform's OpenGL header (glReadPixels for screenshots)

#include "app.hpp"

namespace {

/// Per-user settings folder for the window layout (imgui.ini): the install folder may be read-only.
std::filesystem::path settingsDir() {
    namespace fs = std::filesystem;
    fs::path base;
#if defined(_WIN32)
    if (const char* p = std::getenv("APPDATA")) base = p;
#elif defined(__APPLE__)
    if (const char* h = std::getenv("HOME")) base = fs::path(h) / "Library" / "Application Support";
#else
    if (const char* x = std::getenv("XDG_CONFIG_HOME"); x && *x) base = x;
    else if (const char* h = std::getenv("HOME")) base = fs::path(h) / ".config";
#endif
    if (base.empty()) return {};
    std::error_code ec;
    fs::create_directories(base / "ssembl", ec);
    return ec ? fs::path{} : base / "ssembl";
}

void glfwError(int code, const char* desc) { std::fprintf(stderr, "GLFW error %d: %s\n", code, desc); }

bool writePpm(const std::string& path, int w, int h) {
    std::vector<unsigned char> px(static_cast<size_t>(w) * static_cast<size_t>(h) * 3);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadBuffer(GL_BACK);
    glReadPixels(0, 0, w, h, GL_RGB, GL_UNSIGNED_BYTE, px.data());
    std::ofstream f(path, std::ios::binary);
    if (!f) return false;
    f << "P6\n" << w << " " << h << "\n255\n";
    for (int y = h - 1; y >= 0; --y)  // OpenGL rows run bottom-up
        f.write(reinterpret_cast<const char*>(px.data() + static_cast<size_t>(y) * static_cast<size_t>(w) * 3),
                static_cast<std::streamsize>(w) * 3);
    return static_cast<bool>(f);
}

}  // namespace

int main(int argc, char** argv) {
    std::string dataArg, shotPath, focus, openTool;
    int shotFrames = 8, width = 1600, height = 960;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        auto next = [&]() -> std::string { return i + 1 < argc ? argv[++i] : ""; };
        if (a == "--data") dataArg = next();
        else if (a == "--screenshot") shotPath = next();
        else if (a == "--frames") shotFrames = std::max(2, std::atoi(next().c_str()));
        else if (a == "--focus") focus = next();
        else if (a == "--open") openTool = next();
        else if (a == "--size") {
            const std::string s = next();
            std::sscanf(s.c_str(), "%dx%d", &width, &height);
        } else if (a == "--help" || a == "-h") {
            std::cout << "ssembl-gui [--data DIR] [--screenshot out.ppm] [--frames N] [--focus WINDOW] [--open optimizer|prices] [--size WxH]\n";
            return 0;
        }
    }

    ssembl::Database db;
    try {
        const auto exeDir = ssembl::Database::executableDir(argc > 0 ? argv[0] : nullptr);
        db = ssembl::Database::load(ssembl::Database::findDataDir(dataArg, exeDir));
    } catch (const std::exception& e) {
        std::cerr << "ssembl-gui: cannot load data: " << e.what() << "\n";
        return 1;
    }

    glfwSetErrorCallback(glfwError);
    if (!glfwInit()) return 1;
    const char* glslVersion = "#version 330";
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
#if defined(__APPLE__)
    glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GL_TRUE);
#endif
    const bool shooting = !shotPath.empty();
    float scale = shooting ? 1.0f : ImGui_ImplGlfw_GetContentScaleForMonitor(glfwGetPrimaryMonitor());
    if (scale <= 0) scale = 1.0f;
    GLFWwindow* window = glfwCreateWindow(static_cast<int>(static_cast<float>(width) * scale),
                                          static_cast<int>(static_cast<float>(height) * scale),
                                          "ssembl " SSEMBL_VERSION " - PC build simulator", nullptr, nullptr);
    if (!window) {
        glfwTerminate();
        return 1;
    }
    glfwMakeContextCurrent(window);
    glfwSwapInterval(1);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImPlot::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_DockingEnable;
    static std::string iniPath;  // ImGui keeps the pointer
    if (shooting) {
        io.IniFilename = nullptr;  // always the default layout for screenshots
    } else if (const auto dir = settingsDir(); !dir.empty()) {
        iniPath = (dir / "imgui.ini").string();
        io.IniFilename = iniPath.c_str();
    }
    ImGui::StyleColorsDark();
    ImGuiStyle& style = ImGui::GetStyle();
    style.FrameRounding = 4;
    style.GrabRounding = 4;
    style.TabRounding = 4;
    style.WindowRounding = 0;
    style.ScaleAllSizes(scale);
    style.FontScaleDpi = scale;
    ImGui_ImplGlfw_InitForOpenGL(window, true);
    ImGui_ImplOpenGL3_Init(glslVersion);

    ssembl::gui::App app(std::move(db));
    app.loadPresetsIntoWorkspace(shooting ? 4 : 2);
    if (shooting) app.setCompare({0, 1, 2, 3});
    if (openTool == "optimizer") app.openOptimizer(true);
    if (openTool == "prices") app.showPriceTrend(ssembl::Category::Gpu, "rtx-5070");

    int frame = 0;
    bool running = true;
    while (running && !glfwWindowShouldClose(window)) {
        glfwPollEvents();
        if (glfwGetWindowAttrib(window, GLFW_ICONIFIED) != 0) {
            ImGui_ImplGlfw_Sleep(10);
            continue;
        }
        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplGlfw_NewFrame();
        ImGui::NewFrame();
        running = app.frame();
        if (shooting && frame == 2 && !focus.empty()) ImGui::SetWindowFocus(focus.c_str());
        ImGui::Render();
        int fw = 0, fh = 0;
        glfwGetFramebufferSize(window, &fw, &fh);
        glViewport(0, 0, fw, fh);
        glClearColor(0.08f, 0.09f, 0.11f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
        if (shooting && ++frame >= shotFrames) {
            const bool ok = writePpm(shotPath, fw, fh);
            std::cout << (ok ? "wrote " : "failed to write ") << shotPath << " (" << fw << "x" << fh << ")\n";
            running = false;
        }
        glfwSwapBuffers(window);
    }

    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImPlot::DestroyContext();
    ImGui::DestroyContext();
    glfwDestroyWindow(window);
    glfwTerminate();
    return 0;
}
