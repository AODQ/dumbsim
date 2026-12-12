#pragma once

#include <srat/core-array.hpp>
#include <srat/core-math.hpp>
#include <srat/core-types.hpp>

#include <optional>
#include <string>

// -----------------------------------------------------------------------------
// -- viewport
// -----------------------------------------------------------------------------
// standalone isometric renderer, draws into an offscreen target and shows it in
// an imgui panel. knows nothing of the simulation, it is handed boxes and
// actors in world units with y up

namespace csim
{
	struct Viewport;

	// resolves an opengl function by name, e.g. glfwGetProcAddress
	using ViewportLoader = void * (*)(char const * name);

	// a face of a box is drawn when its bit is set, bit 2 * axis is the face
	// toward negative, and the next bit is the face toward positive
	static constexpr u8 skViewportFacesAll = 0x3fu;
	static constexpr u8 skViewportFaceTop = 0x08u;

	struct ViewportBox {
		f32v3 min;
		f32v3 max;
		f32v3 color;
		u8 faces;
		// walls are cut away by which way they face out of their building,
		//   zero for a wall inside one, so all faces of a wall agree
		bool wall;
		f32v2 outward;
		// faces lit by the lamps of a room, same bits as faces
		u8 indoor;
		// which building it belongs to, zero for none
		u32 building;
		// how strongly light spills out of it onto the street at night
		f32 emit;
	};

	struct ViewportActor {
		// middle of the feet
		f32v3 position;
		// direction faced along the ground, of any length, zero for none
		f32v2 facing;
		f32v3 color;
		// handed back when the actor is picked
		u32 id;
	};

	// a box that can turn, such as a vehicle
	struct ViewportBody {
		// middle of the underside
		f32v3 position;
		// direction of its length along the ground, of length one
		f32v2 heading;
		// along its length, up and across
		f32v3 size;
		f32v3 color;
	};

	// text or a circle floating over a spot, drawn over the view and hidden
	//   with the floor it is on
	struct ViewportLabel {
		// where it is anchored, on the ground
		f32v3 position;
		// how far above that it floats, in meters
		f32 lift;
		// text in a box when it has any, otherwise a circle
		std::string text;
		// circle size in meters
		f32 radius;
		// from 0 to 1
		f32 alpha;
	};

	// what the camera can follow
	struct ViewportFocus {
		f32v3 position;
		// floor the focus stands on, shown as the top one when followed
		i32 level;
	};

	// needs a current opengl 3.3 core context, null if the loader fails
	[[nodiscard]]
	auto viewport_create(ViewportLoader const loader) -> Viewport *;

	auto viewport_destroy(Viewport * const viewport) -> void;

	// replaces the boxes that stay put, costly so only when they change. the
	// camera is centered on them the first time
	auto viewport_scene_set(
		Viewport & viewport,
		srat::slice<ViewportBox const> boxes
	) -> void;

	// replaces the actors that move, cheap enough to call every frame
	auto viewport_actors_set(
		Viewport & viewport,
		srat::slice<ViewportActor const> actors
	) -> void;

	// replaces the turning boxes, cheap enough to call every frame
	auto viewport_bodies_set(
		Viewport & viewport,
		srat::slice<ViewportBody const> bodies
	) -> void;

	// replaces the labels, cheap enough to call every frame
	auto viewport_labels_set(
		Viewport & viewport,
		srat::slice<ViewportLabel const> labels
	) -> void;

	// sets the height of a floor, floors are cut away above the shown one
	auto viewport_level_height_set(
		Viewport & viewport,
		f32 const height
	) -> void;

	// sets the time of day from 0 to 1, midnight being 0, for the light
	auto viewport_time_set(
		Viewport & viewport,
		f32 const dayFraction
	) -> void;

	// shows the floor, clamped to the ones the scene has
	auto viewport_level_set(Viewport & viewport, i32 const level) -> void;

	// returns the actor a right click landed on since the last call, if any
	[[nodiscard]]
	auto viewport_picked_take(Viewport & viewport) -> std::optional<u32>;

	// sets the multisample count, 1 being none, clamped to what the GPU has
	auto viewport_samples_set(Viewport & viewport, i32 const samples) -> void;
	[[nodiscard]]
	auto viewport_samples(Viewport const & viewport) -> i32;
	[[nodiscard]]
	auto viewport_samples_max(Viewport const & viewport) -> i32;

	// turns the distance fog on or off
	auto viewport_fog_set(Viewport & viewport, bool const fog) -> void;
	[[nodiscard]]
	auto viewport_fog(Viewport const & viewport) -> bool;

	// returns the actor the cursor is over, if any
	[[nodiscard]]
	auto viewport_hovered(Viewport const & viewport) -> std::optional<u32>;

	// returns the actor the cursor is over, if any
	[[nodiscard]]
	auto viewport_hovered(Viewport const & viewport) -> std::optional<u32>;

	// writes the next rendered image to a binary ppm file
	auto viewport_capture_request(
		Viewport & viewport,
		std::string const & path
	) -> void;

	// returns true once the requested capture has been written
	[[nodiscard]]
	auto viewport_capture_done(Viewport const & viewport) -> bool;

	// sets what the follow button and checkbox of the panel track, unset
	//   when there is nothing
	auto viewport_focus_set(
		Viewport & viewport,
		std::optional<ViewportFocus> const focus
	) -> void;

	// draws the panel, must be called between imgui's new frame and render
	auto viewport_panel(Viewport & viewport) -> void;
}
