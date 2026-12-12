#pragma once

// -----------------------------------------------------------------------------
// -- app
// -----------------------------------------------------------------------------
// the application, owns a running simulation and draws its interface

namespace csim
{
	struct App;
	struct Viewport;

	[[nodiscard]]
	auto app_create() -> App *;

	auto app_destroy(App * const app) -> void;

	// advances the simulation as configured and draws the interface, must be
	// called between imgui's new frame and render
	auto app_frame(App & app) -> void;

	// sets the viewport the world is drawn in, owned by the caller
	auto app_viewport_set(App & app, Viewport * const viewport) -> void;

	// must be called once the frame is drawn, before it is shown
	auto app_frame_end(App & app) -> void;
}
