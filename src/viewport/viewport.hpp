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
		// see through, drawn after everything solid and casting no shadow
		bool glass;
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
		// share of its length, from the front, that is a hollow cabin with
		//   windows all round, zero for a solid box
		f32 cabin { 0.0f };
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
		// text is plain under the point, instead of in a box above it
		bool below { false };
		// 0 for none, 1 for someone talking to the viewer, 2 for someone
		// they are watching
		u8 tint { 0 };
	};

	// an actor picked out by an outline colour, of the same tints
	struct ViewportHighlight {
		u32 actor;
		u8 tint;
	};

	enum class ViewportViewKind : u8 {
		// nothing to look through
		None,
		Person,
		// a camera fixed high on a wall, looking the way it faces, tilted down
		Camera,
	};

	// what the first person view looks through, set again every frame. a
	//   vehicle could be another kind with its own fields
	struct ViewportView {
		ViewportViewKind kind { ViewportViewKind::None };
		// middle of the feet of a person
		f32v3 position {};
		// direction faced along the ground, of any length, zero for none
		f32v2 facing {};
		// floor stood on
		i32 level { 0 };
		// the actor drawn as this person, which is left out of their view
		std::optional<u32> actor {};
		// for a camera: how high above the floor it hangs in meters, how far
		//   it tilts down in radians, and its vertical field of view in
		//   degrees
		f32 height { 0.0f };
		f32 tilt { 0.0f };
		std::optional<f32> fov {};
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

	// the labels of the first person view, which shows only what the person
	//   sees and hears
	auto viewport_labels_first_set(
		Viewport & viewport,
		srat::slice<ViewportLabel const> labels
	) -> void;

	// returns true if the first person panel showed a view the last time
	[[nodiscard]]
	auto viewport_first_active(Viewport const & viewport) -> bool;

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

	// returns true if there was a right click since the last call, whether or
	//   not it landed on an actor
	[[nodiscard]]
	auto viewport_clicked_take(Viewport & viewport) -> bool;

	// returns the actor a right click landed on since the last call, if any
	[[nodiscard]]
	auto viewport_picked_take(Viewport & viewport) -> std::optional<u32>;

	// sets the multisample count, 1 being none, clamped to what the GPU has
	struct ViewportShadow
	{
		bool enabled;
		// side of the square shadow map in texels
		i32 size;
		// 0 is a hard edge, 1 and 2 filter with 8 and 16 blue noise taps
		i32 soft;
		// reach of the filter in shadow map texels
		f32 radius;
		f32 bias;
	};

	auto viewport_shadow_set(
		Viewport & viewport,
		ViewportShadow const & shadow
	) -> void;

	auto viewport_shadow(Viewport const & viewport) -> ViewportShadow;

	// how much of the ground is covered in puddles, 0 to 1
	auto viewport_wet_set(Viewport & viewport, f32 const wet) -> void;
	[[nodiscard]]
	auto viewport_wet(Viewport const & viewport) -> f32;

	auto viewport_highlights_set(
		Viewport & viewport,
		srat::slice<ViewportHighlight const> const highlights
	) -> void;

	// a line along the bottom of the first person view, and above it in gold
	//   what the viewer is saying, if anything
	auto viewport_status_set(
		Viewport & viewport,
		std::string const & status,
		std::string const & say
	) -> void;

	// the feet of the selected person, drawn standing in a glow, or none
	auto viewport_selected_set(
		Viewport & viewport,
		std::optional<f32v3> const feet
	) -> void;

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

	// writes the next rendered image to a binary ppm file, of the first person
	//   view or the isometric one
	auto viewport_capture_request(
		Viewport & viewport,
		std::string const & path,
		bool const firstPerson = false
	) -> void;

	// returns true once the requested capture has been written
	[[nodiscard]]
	auto viewport_capture_done(Viewport const & viewport) -> bool;

	// the point the camera looks at, which the caller can move to keep the
	//   view in step with another one
	[[nodiscard]]
	auto viewport_target(Viewport const & viewport) -> f32v3;
	auto viewport_target_set(Viewport & viewport, f32v3 const target) -> void;

	// returns the floor shown on top
	[[nodiscard]]
	auto viewport_level(Viewport const & viewport) -> i32;

	// sets what the first person view looks through
	auto viewport_view_set(
		Viewport & viewport,
		ViewportView const & view
	) -> void;

	// draws the isometric panel, must be called between imgui's new frame and
	//   render
	auto viewport_panel_isometric(Viewport & viewport) -> void;

	// draws the first person panel, which says there is no compatible view
	//   unless the view is set
	auto viewport_panel_firstperson(Viewport & viewport) -> void;
}
