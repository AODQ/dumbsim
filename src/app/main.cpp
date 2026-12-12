#include <app/app.hpp>
#include <viewport/viewport.hpp>

#include <GLFW/glfw3.h>
#include <imgui.h>
#include <imgui_impl_glfw.h>
#include <imgui_impl_opengl3.h>

#include <array>
#include <cstdio>
#include <filesystem>

// -----------------------------------------------------------------------------
// -- impl
// -----------------------------------------------------------------------------

static
auto impl_main_glfw_error(
	int const code,
	char const * const description
) -> void
{
	std::fprintf(stderr, "glfw error %d: %s\n", code, description);
}

// loads the first available monospace font, or keeps imgui's default font
static
auto impl_main_font_load(ImGuiIO & io) -> void
{
	static constexpr std::array<char const *, 2> skFontPaths {
		"/usr/share/fonts/TTF/DejaVuSansMono.ttf",
		"/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf",
	};
	for (char const * const path : skFontPaths) {
		if (!std::filesystem::exists(path)) { continue; }
		io.Fonts->AddFontFromFileTTF(path, 16.0f);
		return;
	}
}

// -----------------------------------------------------------------------------
// -- main
// -----------------------------------------------------------------------------

auto main() -> int
{
	// -- window
	glfwSetErrorCallback(impl_main_glfw_error);
	if (!glfwInit()) { return 1; }
	glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
	glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
	glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
	GLFWwindow * const window = (
		glfwCreateWindow(1600, 960, "crime-sim", nullptr, nullptr)
	);
	if (window == nullptr) {
		glfwTerminate();
		return 1;
	}
	glfwMakeContextCurrent(window);
	glfwSwapInterval(1);

	// -- imgui
	// wayland doesn't let windows place themselves, which multiple
	// viewports rely on
	IMGUI_CHECKVERSION();
	ImGui::CreateContext();
	ImGuiIO & io = ImGui::GetIO();
	io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
	if (glfwGetPlatform() != GLFW_PLATFORM_WAYLAND) {
		io.ConfigFlags |= ImGuiConfigFlags_ViewportsEnable;
	}
	ImGui::StyleColorsDark();
	impl_main_font_load(io);
	ImGui_ImplGlfw_InitForOpenGL(window, true);
	ImGui_ImplOpenGL3_Init("#version 330");

	// -- frame loop
	csim::App * const app = csim::app_create();
	csim::Viewport * const viewport = (
		csim::viewport_create(
			reinterpret_cast<csim::ViewportLoader>(glfwGetProcAddress)
		)
	);
	csim::app_viewport_set(*app, viewport);
	while (!glfwWindowShouldClose(window)) {
		glfwPollEvents();
		if (glfwGetWindowAttrib(window, GLFW_ICONIFIED) != 0) {
			ImGui_ImplGlfw_Sleep(10);
			continue;
		}

		ImGui_ImplOpenGL3_NewFrame();
		ImGui_ImplGlfw_NewFrame();
		ImGui::NewFrame();
		ImGui::DockSpaceOverViewport();
		csim::app_frame(*app);
		ImGui::Render();

		int width = 0;
		int height = 0;
		glfwGetFramebufferSize(window, &width, &height);
		glViewport(0, 0, width, height);
		glClearColor(0.08f, 0.08f, 0.09f, 1.0f);
		glClear(GL_COLOR_BUFFER_BIT);
		ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());

		// -- panels dragged out into their own windows
		if ((io.ConfigFlags & ImGuiConfigFlags_ViewportsEnable) != 0) {
			GLFWwindow * const context = glfwGetCurrentContext();
			ImGui::UpdatePlatformWindows();
			ImGui::RenderPlatformWindowsDefault();
			glfwMakeContextCurrent(context);
		}
		csim::app_frame_end(*app);
		glfwSwapBuffers(window);
	}

	// -- shutdown
	csim::viewport_destroy(viewport);
	csim::app_destroy(app);
	ImGui_ImplOpenGL3_Shutdown();
	ImGui_ImplGlfw_Shutdown();
	ImGui::DestroyContext();
	glfwDestroyWindow(window);
	glfwTerminate();
	return 0;
}
