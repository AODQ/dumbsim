#pragma once

// -----------------------------------------------------------------------------
// -- app
// -----------------------------------------------------------------------------
// the application, owns a running simulation and draws its interface

namespace csim
{
	struct App;

	[[nodiscard]]
	auto app_create() -> App *;

	auto app_destroy(App * const app) -> void;

	// advances the simulation as configured and draws the interface, must be
	// called between imgui's new frame and render
	auto app_frame(App & app) -> void;
}
