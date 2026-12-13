#pragma once

#include <sim/path.hpp>
#include <sim/world-site.hpp>

#include <srat/core-array.hpp>
#include <srat/core-math.hpp>
#include <srat/core-types.hpp>

#include <optional>
#include <string>
#include <vector>

// -----------------------------------------------------------------------------
// -- computers
// -----------------------------------------------------------------------------
// computers joined up in networks, with devices plugged into them, such as
//   cctv cameras

namespace csim
{
	struct ComputerNetwork {
		u64 id;

		auto operator<=>(ComputerNetwork const &) const = default;
	};

	struct Computer {
		u64 id;

		auto operator<=>(Computer const &) const = default;
	};

	struct Camera {
		u64 id;

		auto operator<=>(Camera const &) const = default;
	};

	// what can be plugged into a computer
	enum struct ComputerDeviceKind : u8 {
		Camera,
	};

	struct ComputerDevice {
		ComputerDeviceKind kind;
		// the handle's id, by kind
		u64 id;
	};

	struct ComputerNetworkData {
		std::string name;
		// in the order they joined
		std::vector<Computer> computers;
	};

	struct ComputerData {
		std::string name;
		WorldSite site;
		ZonePosition position;
		std::optional<ComputerNetwork> network;
		// in the order plugged in
		std::vector<ComputerDevice> devices;
	};

	// a cctv camera, mounted in a corner and looking into a room
	struct CameraData {
		std::string name;
		Computer computer;
		WorldSite site;
		ZonePosition position;
		// unit length
		f32v2 facing;
		// the whole angle it sees across, in radians
		f32 fieldOfView;
		// how far it sees, in tiles
		i32 range;
		// how well it works, from 0 to 1, which scales what it makes out
		f32 quality { 1.0f };
	};

	// how wide a camera sees
	static constexpr f32 skCameraFieldOfView = 1.5707964f;
	// the most a camera sees, in tiles, and the most cameras in a building
	static constexpr i32 skCameraRangeMax = 14;
	static constexpr u32 skCamerasPerBuildingMax = 3u;

	// gives every store, tavern and office a computer on a network of its own,
	//   with cameras looking into its rooms, once the world is built
	auto computers_install() -> void;

	// removes every network, computer and camera
	auto computers_clear() -> void;

	// -- networks
	[[nodiscard]]
	auto computer_networks() -> srat::slice<ComputerNetwork const>;

	[[nodiscard]]
	auto computer_network_data(
		ComputerNetwork const network
	) -> ComputerNetworkData const &;

	// -- computers
	[[nodiscard]]
	auto computers() -> srat::slice<Computer const>;

	[[nodiscard]]
	auto computer_valid(Computer const computer) -> bool;

	[[nodiscard]]
	auto computer_data(Computer const computer) -> ComputerData const &;

	// returns the computer on the tile, if any
	[[nodiscard]]
	auto computer_at(ZonePosition const & position) -> std::optional<Computer>;

	// returns every camera the computer can see through: its own, and those
	//   of every computer on its network
	[[nodiscard]]
	auto computer_cameras(Computer const computer) -> std::vector<Camera>;

	// -- cameras
	[[nodiscard]]
	auto cameras() -> srat::slice<Camera const>;

	[[nodiscard]]
	auto camera_valid(Camera const camera) -> bool;

	[[nodiscard]]
	auto camera_data(Camera const camera) -> CameraData const &;

	// returns the camera on the tile, if any
	[[nodiscard]]
	auto camera_at(ZonePosition const & position) -> std::optional<Camera>;

	// sets how well the camera works, clamped from 0 to 1
	auto camera_quality_set(Camera const camera, f32 const quality) -> void;

	// returns true if the tile is within the camera's angle and range, not
	//   minding walls in the way
	[[nodiscard]]
	auto camera_covers(Camera const camera, ZonePosition const & tile) -> bool;
}
