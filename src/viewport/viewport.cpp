#include <viewport/viewport.hpp>

#include <srat/core-array.hpp>
#include <srat/core-math.hpp>
#include <srat/core-types.hpp>

#include <glad/glad.h>
#include <imgui.h>

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

// -----------------------------------------------------------------------------
// -- impl
// -----------------------------------------------------------------------------

// shared by the shaders that decide what is cut away. wall holds the direction
// a wall faces out of its building in xy, so every face of the wall, inside or
// out, agrees on whether the wall is near the camera, and 1 in z for walls
static constexpr char const * skImplViewportHiddenFrag = R"(
uniform float uCutY;
uniform float uFloorY;
uniform float uWaist;
uniform vec3 uPivot;
uniform vec3 uForward;

bool hidden(vec3 world, vec3 wall)
{
	bool isWall = wall.z > 0.5;
	vec3 outward = vec3(wall.x, 0.0, wall.y);
	bool hasOutward = dot(outward, outward) > 0.01;
	bool facing = hasOutward && dot(outward, uForward) < 0.0;

	// above the shown floor only the walls away from the camera remain
	if (world.y > uCutY) { return !isWall || !hasOutward || facing; }

	// on the shown floor the walls toward the camera drop to the waist, and
	// so do inner walls between the camera and the pivot
	if (isWall && world.y > uFloorY + uWaist) {
		if (facing) { return true; }
		if (!hasOutward && dot(world - uPivot, uForward) < 0.0) {
			return true;
		}
	}
	return false;
}
)";

static constexpr char const * skImplViewportSceneVert = R"(
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec3 aNormal;
layout(location = 2) in vec3 aColor;
layout(location = 3) in vec3 aWall;
layout(location = 4) in float aIndoor;
layout(location = 5) in float aBuilding;
uniform mat4 uViewProj;
uniform mat4 uLightViewProj;
out vec3 vNormal;
out vec3 vColor;
out vec3 vWorld;
out vec3 vWall;
out float vIndoor;
out float vBuilding;
out vec4 vLight;
void main()
{
	vBuilding = aBuilding;
	vNormal = aNormal;
	vColor = aColor;
	vWorld = aPos;
	vWall = aWall;
	vIndoor = aIndoor;
	vLight = uLightViewProj * vec4(aPos, 1.0);
	gl_Position = uViewProj * vec4(aPos, 1.0);
}
)";

// shadows are sharp, the map is sampled without filtering. fog thickens with
// distance along the view and settles toward the ground. inside is lit evenly
// by the lamps, and outside by the sun
static constexpr char const * skImplViewportSceneFrag = R"(
in vec3 vNormal;
in vec3 vColor;
in vec3 vWorld;
in vec3 vWall;
in float vIndoor;
in float vBuilding;
in vec4 vLight;
uniform sampler2DShadow uShadow;
uniform vec3 uSunDir;
uniform vec3 uSunColor;
uniform vec3 uAmbient;
uniform vec3 uInterior;
uniform vec3 uFogColor;
uniform float uFogDensity;
uniform float uViewDepth;
uniform vec2 uHoverTile;
uniform sampler2D uSpill;
uniform vec4 uSpillRect;
uniform float uBuilding;
uniform float uNight;
uniform float uDim;
uniform int uSilhouette;
out vec4 oColor;

void main()
{
	if (hidden(vWorld, vWall)) { discard; }
	if (uSilhouette == 1) {
		oColor = vec4(mix(vColor, vec3(1.0), 0.35), 0.55);
		return;
	}
	vec3 n = normalize(vNormal);
	if (!gl_FrontFacing) { n = -n; }
	vec3 color;
	if (vIndoor > 0.5) {
		color = vColor * uInterior * (0.75 + 0.25 * (n.y * 0.5 + 0.5));
		if (uBuilding > 0.5 && abs(vBuilding - uBuilding) > 0.5) {
			color *= uDim;
		}
	}
	else {
		vec3 uvz = vLight.xyz / vLight.w * 0.5 + 0.5;
		float lit = 1.0;
		if (uvz.x > 0.0 && uvz.x < 1.0 && uvz.y > 0.0 && uvz.y < 1.0) {
			lit = texture(uShadow, vec3(uvz.xy, uvz.z - 0.0015));
		}
		float diffuse = max(dot(n, uSunDir), 0.0) * lit;
		color = vColor * (uAmbient + uSunColor * diffuse);

		// light from the windows is only a fill on the street and the
		// lower walls
		vec2 spillAt = (vWorld.xz - uSpillRect.xy) * uSpillRect.zw;
		float spill = texture(uSpill, spillAt).r * uNight;
		spill *= 1.0 - smoothstep(0.3, 1.8, vWorld.y);
		color += vColor * vec3(1.0, 0.7, 0.4) * spill * 0.9;
	}
	bool onTile = (
		vNormal.y > 0.5
		&& abs(vWorld.y - uFloorY) < 0.2
		&& floor(vWorld.xz / 0.75) == uHoverTile
	);
	if (onTile) { color = mix(color, vec3(1.0, 0.95, 0.5), 0.45); }
	float low = exp(-max(vWorld.y, 0.0) * 0.35);
	float fog = 1.0 - exp(-uFogDensity * uViewDepth * low);
	oColor = vec4(mix(color, uFogColor, fog), 1.0);
}
)";

static constexpr char const * skImplViewportDepthVert = R"(
layout(location = 0) in vec3 aPos;
layout(location = 3) in vec3 aWall;
uniform mat4 uLightViewProj;
out vec3 vWorld;
out vec3 vWall;
void main()
{
	vWorld = aPos;
	vWall = aWall;
	gl_Position = uLightViewProj * vec4(aPos, 1.0);
}
)";

static constexpr char const * skImplViewportDepthFrag = R"(
in vec3 vWorld;
in vec3 vWall;
void main()
{
	if (hidden(vWorld, vWall)) { discard; }
}
)";

// side of the square shadow map in texels
static constexpr i32 skImplViewportShadowSize = 2048;
// angle the view looks down at, atan(1 / sqrt(2)) makes the isometric
static constexpr f32 skImplViewportPitch = 0.6154797f;
// how far the camera and the sun sit from the target, in world units
static constexpr f32 skImplViewportCameraDistance = 100.0f;
static constexpr f32 skImplViewportSunDistance = 150.0f;
static constexpr f32 skImplViewportClipFar = 200.0f;
static constexpr f32 skImplViewportSunClipFar = 400.0f;
static constexpr f32 skImplViewportZoomMin = 2.0f;
static constexpr f32 skImplViewportZoomMax = 60.0f;
// pixels the right button may move and still count as a click
// how far under the floor above the cut is made, so no slab shows
static constexpr f32 skImplViewportSlabCut = 0.16f;
// height of the walls left standing in front of the pivot, in meters
static constexpr f32 skImplViewportWaist = 1.2f;
// how far light spills from a window, in meters, and the texels per meter
static constexpr f32 skImplViewportSpillReach = 4.5f;
static constexpr f32 skImplViewportSpillDensity = 2.0f;
// how dark the rooms of the buildings the focus isn't in are made
static constexpr f32 skImplViewportDim = 0.5f;
// size of the minimap on screen in pixels along its longer side
static constexpr f32 skImplViewportMinimapSize = 200.0f;
// side of a tile in world units
static constexpr f32 skImplViewportTileSize = 0.75f;
// size of the text in labels, in pixels
static constexpr f32 skImplViewportTextSize = 14.0f;
static constexpr f32 skImplViewportClickSlop = 4.0f;
// radians of yaw per pixel the mouse drags
static constexpr f32 skImplViewportYawPerPixel = 0.008f;
// world units per second the camera pans per unit of zoom
static constexpr f32 skImplViewportPanSpeed = 1.5f;

// size of an actor in world units
static constexpr f32 skImplViewportActorWidth = 0.4f;
static constexpr f32 skImplViewportActorBody = 1.3f;
static constexpr f32 skImplViewportActorHead = 0.4f;

struct ImplViewportVertex {
	f32v3 position;
	f32v3 normal;
	f32v3 color;
	// outward direction in xy and 1 in z for walls, otherwise zero
	f32v3 wall;
	// 1 when lit by the lamps of a room
	f32 indoor;
	f32 building;
};

struct ImplViewportMesh {
	u32 vao;
	u32 vbo;
	i32 vertexCount;
};

struct ImplViewportCamera {
	f32v3 eye;
	f32v3 forward;
	f32v3 right;
	f32v3 up;
	f32m44 viewProj;
	// half the size of the view in world units
	f32v2 half;
};

struct csim::Viewport {
	// -- camera
	f32v3 target;
	// turn around the up axis, in radians
	f32 yaw;
	// half the height of the view in world units
	f32 zoom;

	// -- floors
	f32 levelHeight;
	// floor shown on top, everything above is cut away
	i32 level;
	// lowest and highest height of the scene
	f32 sceneLow;
	f32 sceneHigh;
	std::optional<csim::ViewportFocus> focus;
	// keeps the camera and floor on the focus
	bool follow;

	// -- sun
	// from 0 to 1, midnight being 0
	f32 dayFraction;
	f32 fogDensity;
	bool fog;

	// -- multisampling, drawn into msFbo and resolved into colorFbo
	i32 samples;
	i32 samplesMax;
	// sample count the targets were last allocated with
	i32 samplesApplied;
	u32 msFbo;
	u32 msColor;
	u32 msDepth;

	// -- scene
	u32 sceneProgram;
	u32 depthProgram;
	// boxes that stay put
	ImplViewportMesh scene;
	// actors, rebuilt as they move
	ImplViewportMesh actors;
	// vehicles, rebuilt as they move
	ImplViewportMesh bodies;
	std::vector<csim::ViewportLabel> labels;
	// set once the camera has been centered on a scene
	bool hasScene;

	// -- targets
	u32 shadowFbo;
	u32 shadowTexture;
	u32 colorFbo;
	u32 colorTexture;
	u32 depthBuffer;
	i32v2 size;

	// -- last right click that landed on the ground
	bool hasPick;
	f32v3 pick;
	// actors as given, for picking, and the one the last click landed on
	std::vector<csim::ViewportActor> actorList;
	std::optional<u32> picked;
	// what the cursor is over, the actor taking precedence over the tile
	std::optional<u32> hoverActor;
	std::optional<i32v2> hoverTile;

	// -- buildings by tile, and the light spilling from their windows
	std::unordered_map<u64, u32> buildingTiles;
	u32 spillTexture;
	f32v4 spillRect;

	// -- top down picture of the ground floor, by tile, over the given tiles
	u32 minimapTexture;
	i32v2 minimapOrigin;
	i32v2 minimapTiles;

	// -- image to write after the next draw
	std::string capturePath;
	bool captureDone;
};

static
auto impl_viewport_shader(
	u32 const kind,
	char const * const source
) -> u32
{
	u32 const shader = glCreateShader(kind);
	srat::array<char const *, 3> const sources {
		"#version 330 core\n",
		kind == GL_FRAGMENT_SHADER ? skImplViewportHiddenFrag : "",
		source,
	};
	glShaderSource(shader, 3, sources.ptr(), nullptr);
	glCompileShader(shader);
	i32 ok = 0;
	glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
	if (ok == GL_FALSE) {
		srat::array<char, 1024> log {};
		glGetShaderInfoLog(shader, 1024, nullptr, log.ptr());
		std::fprintf(stderr, "viewport shader: %s\n", log.ptr());
	}
	return shader;
}

static
auto impl_viewport_program(
	char const * const vert,
	char const * const frag
) -> u32
{
	u32 const program = glCreateProgram();
	u32 const vertShader = impl_viewport_shader(GL_VERTEX_SHADER, vert);
	u32 const fragShader = impl_viewport_shader(GL_FRAGMENT_SHADER, frag);
	glAttachShader(program, vertShader);
	glAttachShader(program, fragShader);
	glLinkProgram(program);
	glDeleteShader(vertShader);
	glDeleteShader(fragShader);
	return program;
}

static
auto impl_viewport_uniform_m44(
	u32 const program,
	char const * const name,
	f32m44 const & value
) -> void
{
	glUniformMatrix4fv(
		glGetUniformLocation(program, name), 1, GL_FALSE, value.m.ptr()
	);
}

static
auto impl_viewport_uniform_v3(
	u32 const program,
	char const * const name,
	f32v3 const value
) -> void
{
	glUniform3f(
		glGetUniformLocation(program, name), value.x, value.y, value.z
	);
}

static
auto impl_viewport_uniform_f32(
	u32 const program,
	char const * const name,
	f32 const value
) -> void
{
	glUniform1f(glGetUniformLocation(program, name), value);
}

// returns a corner of a box face, the index winds counterclockwise seen from
// outside the box
static
auto impl_viewport_box_corner(
	srat::array<f32, 3> const & min,
	srat::array<f32, 3> const & max,
	usize const axis,
	bool const positive,
	usize const index
) -> f32v3
{
	usize const across = (axis + 1u) % 3u;
	usize const up = (axis + 2u) % 3u;
	usize const wound = positive ? index : 3u - index;
	srat::array<f32, 3> at {};
	at[axis] = positive ? max[axis] : min[axis];
	at[across] = (wound == 1u || wound == 2u) ? max[across] : min[across];
	at[up] = (wound >= 2u) ? max[up] : min[up];
	return { at[0], at[1], at[2] };
}

static
auto impl_viewport_box(
	std::vector<ImplViewportVertex> & out,
	f32v3 const lo,
	f32v3 const hi,
	f32v3 const color,
	u8 const faces,
	f32v3 const wall = {},
	u8 const indoor = 0u,
	u32 const building = 0u
) -> void
{
	srat::array<f32, 3> const min {{ lo.x, lo.y, lo.z }};
	srat::array<f32, 3> const max {{ hi.x, hi.y, hi.z }};
	for (usize axis = 0u; axis < 3u; ++axis) {
		for (bool const positive : { false, true }) {
			usize const face = axis * 2u + (positive ? 1u : 0u);
			if (((faces >> face) & 1u) == 0u) { continue; }
			srat::array<f32, 3> unit {};
			unit[axis] = positive ? 1.0f : -1.0f;
			f32v3 const normal { unit[0], unit[1], unit[2] };
			for (usize const index : { 0u, 1u, 2u, 0u, 2u, 3u }) {
				out.push_back(
					ImplViewportVertex {
						.position = impl_viewport_box_corner(
							min, max, axis, positive, index
						),
						.normal = normal,
						.color = color,
						.wall = wall,
						.indoor = ((indoor >> face) & 1u) != 0u ? 1.0f : 0.0f,
						.building = static_cast<f32>(building),
					}
				);
			}
		}
	}
}

// returns a mesh with its vertex layout set up and no vertices
static
auto impl_viewport_mesh_create() -> ImplViewportMesh
{
	ImplViewportMesh mesh {};
	glGenVertexArrays(1, &mesh.vao);
	glGenBuffers(1, &mesh.vbo);
	glBindVertexArray(mesh.vao);
	glBindBuffer(GL_ARRAY_BUFFER, mesh.vbo);
	for (u32 attribute = 0u; attribute < 6u; ++attribute) {
		glEnableVertexAttribArray(attribute);
		glVertexAttribPointer(
			attribute,
			attribute >= 4u ? 1 : 3,
			GL_FLOAT,
			GL_FALSE,
			sizeof(ImplViewportVertex),
			reinterpret_cast<void *>(
				attribute < 4u
				? attribute * sizeof(f32v3)
				: 4u * sizeof(f32v3) + (attribute - 4u) * sizeof(f32)
			)
		);
	}
	glBindVertexArray(0);
	return mesh;
}

static
auto impl_viewport_mesh_destroy(ImplViewportMesh & mesh) -> void
{
	glDeleteVertexArrays(1, &mesh.vao);
	glDeleteBuffers(1, &mesh.vbo);
}

static
auto impl_viewport_mesh_set(
	ImplViewportMesh & mesh,
	std::vector<ImplViewportVertex> const & vertices
) -> void
{
	mesh.vertexCount = static_cast<i32>(vertices.size());
	glBindBuffer(GL_ARRAY_BUFFER, mesh.vbo);
	glBufferData(
		GL_ARRAY_BUFFER,
		static_cast<GLsizeiptr>(vertices.size() * sizeof(ImplViewportVertex)),
		vertices.data(),
		GL_DYNAMIC_DRAW
	);
}

static
auto impl_viewport_mesh_draw(ImplViewportMesh const & mesh) -> void
{
	glBindVertexArray(mesh.vao);
	glDrawArrays(GL_TRIANGLES, 0, mesh.vertexCount);
}

static
auto impl_viewport_mix(
	f32v3 const a,
	f32v3 const b,
	f32 const t
) -> f32v3
{
	return a + (b - a) * t;
}

// adds a flat arc on the ground around a person's feet with an arrowhead at
//   its middle, pointing the way they face
static
auto impl_viewport_arc(
	std::vector<ImplViewportVertex> & out,
	f32v3 const feet,
	f32v2 const facing,
	f32v3 const color
) -> void
{
	f32 const lift = 0.03f;
	f32 const inner = 0.55f;
	f32 const outer = 0.72f;
	f32 const tip = 1.05f;
	f32 const span = 0.7f;
	f32 const angle = std::atan2(facing.y, facing.x);
	f32v3 const shade = impl_viewport_mix(color, { 1.0f, 1.0f, 1.0f }, 0.6f);
	auto const point = [&](f32 const radius, f32 const theta) -> f32v3 {
		return {
			feet.x + std::cos(theta) * radius,
			feet.y + lift,
			feet.z + std::sin(theta) * radius,
		};
	};
	auto const triangle = [&](f32v3 const a, f32v3 const b, f32v3 const c) {
		for (f32v3 const position : { a, b, c }) {
			out.push_back(
				ImplViewportVertex {
					.position = position,
					.normal = { 0.0f, 1.0f, 0.0f },
					.color = shade,
					.wall = {},
					.indoor = 0.0f,
					.building = 0.0f,
				}
			);
		}
	};
	u32 const segments = 6u;
	for (u32 segment = 0u; segment < segments; ++segment) {
		f32 const t0 = angle - span + 2.0f * span * static_cast<f32>(segment) / (
			static_cast<f32>(segments)
		);
		f32 const t1 = t0 + 2.0f * span / static_cast<f32>(segments);
		triangle(point(inner, t0), point(outer, t1), point(outer, t0));
		triangle(point(inner, t0), point(inner, t1), point(outer, t1));
	}
	triangle(
		point(outer, angle + 0.25f), point(tip, angle),
		point(outer, angle - 0.25f)
	);
}

// adds a stand-in person, a body and a head with a marker toward the facing
static
auto impl_viewport_actor(
	std::vector<ImplViewportVertex> & out,
	csim::ViewportActor const & actor,
	bool const highlight
) -> void
{
	f32v3 const tint = (
		highlight
		? impl_viewport_mix(actor.color, { 1.0f, 1.0f, 1.0f }, 0.55f)
		: actor.color
	);
	f32 const half = skImplViewportActorWidth * 0.5f;
	f32v3 const feet = actor.position;
	f32 const body = skImplViewportActorBody;
	f32 const head = skImplViewportActorHead;
	impl_viewport_box(
		out,
		{ feet.x - half, feet.y, feet.z - half },
		{ feet.x + half, feet.y + body, feet.z + half },
		tint,
		csim::skViewportFacesAll
	);
	f32v3 const skin = { 0.85f, 0.7f, 0.58f };
	f32v3 const top = feet + f32v3 { 0.0f, body, 0.0f };
	impl_viewport_box(
		out,
		{ top.x - head * 0.5f, top.y, top.z - head * 0.5f },
		{ top.x + head * 0.5f, top.y + head, top.z + head * 0.5f },
		skin,
		csim::skViewportFacesAll
	);

	// -- facing marker on the head
	f32 const length = std::hypot(actor.facing.x, actor.facing.y);
	if (length <= 0.0f) { return; }
	f32v2 const unit = actor.facing / length;
	f32v3 const nose = (
		top + f32v3 { unit.x * head * 0.6f, head * 0.5f, unit.y * head * 0.6f }
	);
	impl_viewport_arc(out, feet, unit, tint);
	f32 const reach = 0.08f;
	impl_viewport_box(
		out,
		{ nose.x - reach, nose.y - reach, nose.z - reach },
		{ nose.x + reach, nose.y + reach, nose.z + reach },
		{ 0.15f, 0.1f, 0.1f },
		csim::skViewportFacesAll
	);
}

// adds a box turned around the up axis to head along the body's heading
static
auto impl_viewport_body(
	std::vector<ImplViewportVertex> & out,
	csim::ViewportBody const & body
) -> void
{
	std::vector<ImplViewportVertex> local;
	f32v3 const half = body.size * 0.5f;
	impl_viewport_box(
		local,
		{ -half.x, 0.0f, -half.z },
		{ half.x, body.size.y, half.z },
		body.color,
		csim::skViewportFacesAll
	);
	f32v2 const h = body.heading;
	for (ImplViewportVertex vertex : local) {
		vertex.position = {
			body.position.x + h.x * vertex.position.x - h.y * vertex.position.z,
			body.position.y + vertex.position.y,
			body.position.z + h.y * vertex.position.x + h.x * vertex.position.z,
		};
		vertex.normal = {
			h.x * vertex.normal.x - h.y * vertex.normal.z,
			vertex.normal.y,
			h.y * vertex.normal.x + h.x * vertex.normal.z,
		};
		out.push_back(vertex);
	}
}

// the target the scene is drawn into
static
auto impl_viewport_draw_fbo(csim::Viewport const & viewport) -> u32
{
	return viewport.samples > 1 ? viewport.msFbo : viewport.colorFbo;
}

// reallocates the color target when the panel changes size or the sample
//   count changes
static
auto impl_viewport_resize(
	csim::Viewport & viewport,
	i32v2 const size
) -> void
{
	if (
		size.x == viewport.size.x && size.y == viewport.size.y
		&& viewport.samplesApplied == viewport.samples
	) { return; }
	viewport.size = size;
	viewport.samplesApplied = viewport.samples;
	glBindRenderbuffer(GL_RENDERBUFFER, viewport.msColor);
	glRenderbufferStorageMultisample(
		GL_RENDERBUFFER, viewport.samples, GL_RGBA8, size.x, size.y
	);
	glBindRenderbuffer(GL_RENDERBUFFER, viewport.msDepth);
	glRenderbufferStorageMultisample(
		GL_RENDERBUFFER, viewport.samples, GL_DEPTH_COMPONENT24, size.x,
		size.y
	);
	glBindTexture(GL_TEXTURE_2D, viewport.colorTexture);
	glTexImage2D(
		GL_TEXTURE_2D, 0, GL_RGBA8, size.x, size.y, 0, GL_RGBA,
		GL_UNSIGNED_BYTE, nullptr
	);
	glBindRenderbuffer(GL_RENDERBUFFER, viewport.depthBuffer);
	glRenderbufferStorage(
		GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, size.x, size.y
	);
}

static
auto impl_viewport_camera(
	csim::Viewport const & viewport,
	f32 const aspect
) -> ImplViewportCamera
{
	f32 const pitchCos = std::cos(skImplViewportPitch);
	f32v3 const forward = f32v3_normalize(
		f32v3 {
			.x = -std::sin(viewport.yaw) * pitchCos,
			.y = -std::sin(skImplViewportPitch),
			.z = -std::cos(viewport.yaw) * pitchCos,
		}
	);
	f32v3 const up { 0.0f, 1.0f, 0.0f };
	f32v3 const eye = (
		viewport.target - forward * skImplViewportCameraDistance
	);
	f32v3 const right = f32v3_normalize(f32v3_cross(forward, up));
	f32v2 const half { viewport.zoom * aspect, viewport.zoom };
	f32m44 const view = f32m44_lookat(eye, viewport.target, up);
	f32m44 const proj = (
		f32m44_ortho(half, 1.0f, skImplViewportClipFar)
	);
	return {
		.eye = eye,
		.forward = forward,
		.right = right,
		.up = f32v3_cross(right, forward),
		.viewProj = proj * view,
		.half = half,
	};
}

struct ImplViewportLight {
	f32v3 sunDir;
	f32v3 sunColor;
	f32v3 ambient;
	f32v3 interior;
	f32 night;
	f32v3 sky;
};

static
auto impl_viewport_smoothstep(
	f32 const lo,
	f32 const hi,
	f32 const x
) -> f32
{
	f32 const t = f32_clamp((x - lo) / (hi - lo), 0.0f, 1.0f);
	return t * t * (3.0f - 2.0f * t);
}

// the sun rises at a quarter of the day and sets at three quarters, going
// orange near the horizon and black below it. rooms are white by day and
// orange by lamp at night
static
auto impl_viewport_light(csim::Viewport const & viewport) -> ImplViewportLight
{
	f32 const phase = (viewport.dayFraction - 0.25f) * 6.2831853f;
	f32 const height = std::sin(phase);
	f32 const day = impl_viewport_smoothstep(-0.05f, 0.35f, height);
	f32 const warm = 1.0f - impl_viewport_smoothstep(0.1f, 0.6f, height);
	f32v3 const white { 0.95f, 0.92f, 0.85f };
	f32v3 const orange { 1.0f, 0.5f, 0.2f };
	f32v3 const lamp { 1.0f, 0.75f, 0.45f };
	f32v3 const moon { 0.35f, 0.42f, 0.7f };
	return ImplViewportLight {
		.sunDir = f32v3_normalize(
			f32v3 {
				std::cos(phase) * 0.85f, f32_max(std::abs(height), 0.3f), 0.35f
			}
		),
		.sunColor = impl_viewport_mix(
			impl_viewport_mix(white, orange, warm) * day * 1.0f, moon, 1.0f - day
		),
		.ambient = impl_viewport_mix(
			f32v3 { 0.16f, 0.19f, 0.3f }, f32v3 { 0.4f, 0.43f, 0.5f }, day
		),
		.interior = impl_viewport_mix(lamp * 1.1f, white * 0.95f, day),
		.night = 1.0f - day,
		.sky = impl_viewport_mix(
			f32v3 { 0.04f, 0.05f, 0.1f },
			impl_viewport_mix(
				f32v3 { 0.62f, 0.68f, 0.74f }, f32v3 { 0.9f, 0.55f, 0.35f },
				warm
			),
			day
		),
	};
}

// returns the key of the tile a point on the ground is over
static
auto impl_viewport_tile_key(f32 const x, f32 const z) -> u64
{
	i64 const tx = static_cast<i64>(std::floor(x / skImplViewportTileSize));
	i64 const tz = static_cast<i64>(std::floor(z / skImplViewportTileSize));
	return (
		(static_cast<u64>(tx + 100000) << 32) | static_cast<u64>(tz + 100000)
	);
}

// bakes the light of the windows into a texture over the ground, each one
//   lighting what is in front of it and fading with the distance
static
auto impl_viewport_spill_bake(
	csim::Viewport & viewport,
	srat::slice<csim::ViewportBox const> const boxes,
	f32v3 const lo,
	f32v3 const hi
) -> void
{
	f32 const density = skImplViewportSpillDensity;
	f32 const reach = skImplViewportSpillReach;
	f32v2 const origin { lo.x - reach, lo.z - reach };
	i32v2 const size {
		static_cast<i32>((hi.x - lo.x + reach * 2.0f) * density) + 1,
		static_cast<i32>((hi.z - lo.z + reach * 2.0f) * density) + 1,
	};
	std::vector<u8> texels(static_cast<usize>(size.x * size.y), 0u);
	for (usize index = 0u; index < boxes.size(); ++index) {
		csim::ViewportBox const & box = boxes[index];
		f32 const length = std::hypot(box.outward.x, box.outward.y);
		if (box.emit <= 0.0f || length < 0.5f) { continue; }
		f32v2 const out { box.outward.x / length, box.outward.y / length };
		f32v2 const middle {
			(box.min.x + box.max.x) * 0.5f, (box.min.z + box.max.z) * 0.5f
		};
		i32 const x0 = std::max(
			static_cast<i32>((middle.x - reach - origin.x) * density), 0
		);
		i32 const x1 = std::min(
			static_cast<i32>((middle.x + reach - origin.x) * density), size.x - 1
		);
		i32 const y0 = std::max(
			static_cast<i32>((middle.y - reach - origin.y) * density), 0
		);
		i32 const y1 = std::min(
			static_cast<i32>((middle.y + reach - origin.y) * density), size.y - 1
		);
		for (i32 y = y0; y <= y1; ++y) {
			for (i32 x = x0; x <= x1; ++x) {
				f32v2 const at {
					origin.x + (static_cast<f32>(x) + 0.5f) / density,
					origin.y + (static_cast<f32>(y) + 0.5f) / density,
				};
				f32v2 const d { at.x - middle.x, at.y - middle.y };
				f32 const distance = std::hypot(d.x, d.y);
				f32 const front = d.x * out.x + d.y * out.y;
				if (distance >= reach || front < 0.3f) { continue; }
				f32 const fade = 1.0f - distance / reach;
				f32 const cone = front / distance;
				f32 const light = fade * fade * cone * box.emit;
				u8 & texel = texels[static_cast<usize>(y * size.x + x)];
				texel = static_cast<u8>(
					std::min(255.0f, static_cast<f32>(texel) + light * 255.0f)
				);
			}
		}
	}
	glBindTexture(GL_TEXTURE_2D, viewport.spillTexture);
	glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
	glTexImage2D(
		GL_TEXTURE_2D, 0, GL_R8, size.x, size.y, 0, GL_RED,
		GL_UNSIGNED_BYTE, texels.data()
	);
	viewport.spillRect = {
		origin.x, origin.y,
		1.0f / (static_cast<f32>(size.x) / density),
		1.0f / (static_cast<f32>(size.y) / density),
	};
}

static
auto impl_viewport_draw_meshes(csim::Viewport const & viewport) -> void
{
	impl_viewport_mesh_draw(viewport.scene);
	impl_viewport_mesh_draw(viewport.actors);
	impl_viewport_mesh_draw(viewport.bodies);
}

// returns the height above which everything is cut away, just under the slab
//   of the floor above the shown one
static
auto impl_viewport_cut(csim::Viewport const & viewport) -> f32
{
	f32 const above = static_cast<f32>(viewport.level + 1);
	return above * viewport.levelHeight - skImplViewportSlabCut;
}

// returns the floor clamped to the ones the scene has
static
auto impl_viewport_level_clamp(
	csim::Viewport const & viewport,
	i32 const level
) -> i32
{
	i32 const low = static_cast<i32>(
		std::floor((viewport.sceneLow + 0.2f) / viewport.levelHeight)
	);
	i32 const high = static_cast<i32>(
		std::floor(viewport.sceneHigh / viewport.levelHeight)
	);
	return std::clamp(level, low, std::max(low, high));
}

// sets what the cutaway of the shaders needs
static
auto impl_viewport_uniform_cut(
	csim::Viewport const & viewport,
	ImplViewportCamera const & camera,
	u32 const program
) -> void
{
	impl_viewport_uniform_f32(program, "uCutY", impl_viewport_cut(viewport));
	impl_viewport_uniform_f32(
		program, "uFloorY",
		static_cast<f32>(viewport.level) * viewport.levelHeight
	);
	impl_viewport_uniform_f32(program, "uWaist", skImplViewportWaist);
	impl_viewport_uniform_v3(program, "uForward", camera.forward);
	impl_viewport_uniform_v3(
		program, "uPivot",
		viewport.focus ? viewport.focus->position : viewport.target
	);
}

static
auto impl_viewport_draw_shadow(
	csim::Viewport const & viewport,
	ImplViewportCamera const & camera,
	f32m44 const & lightViewProj
) -> void
{
	glBindFramebuffer(GL_FRAMEBUFFER, viewport.shadowFbo);
	glViewport(0, 0, skImplViewportShadowSize, skImplViewportShadowSize);
	glClear(GL_DEPTH_BUFFER_BIT);
	glUseProgram(viewport.depthProgram);
	impl_viewport_uniform_m44(
		viewport.depthProgram, "uLightViewProj", lightViewProj
	);
	impl_viewport_uniform_cut(viewport, camera, viewport.depthProgram);
	impl_viewport_draw_meshes(viewport);
}

static
auto impl_viewport_draw_scene(
	csim::Viewport const & viewport,
	ImplViewportCamera const & camera,
	f32m44 const & lightViewProj,
	ImplViewportLight const & light
) -> void
{
	u32 const program = viewport.sceneProgram;
	f32v3 const sky = light.sky;
	glBindFramebuffer(GL_FRAMEBUFFER, impl_viewport_draw_fbo(viewport));
	glViewport(0, 0, viewport.size.x, viewport.size.y);
	glClearColor(sky.x, sky.y, sky.z, 1.0f);
	glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
	glUseProgram(program);
	impl_viewport_uniform_m44(program, "uViewProj", camera.viewProj);
	impl_viewport_uniform_m44(program, "uLightViewProj", lightViewProj);
	impl_viewport_uniform_v3(program, "uSunDir", light.sunDir);
	impl_viewport_uniform_v3(program, "uSunColor", light.sunColor);
	impl_viewport_uniform_v3(program, "uAmbient", light.ambient);
	impl_viewport_uniform_v3(program, "uInterior", light.interior);
	impl_viewport_uniform_v3(program, "uFogColor", sky);
	impl_viewport_uniform_f32(
		program, "uFogDensity", viewport.fog ? viewport.fogDensity : 0.0f
	);
	impl_viewport_uniform_f32(program, "uViewDepth", 60.0f);
	impl_viewport_uniform_cut(viewport, camera, program);
	f32v2 const hover = (
		viewport.hoverTile
		? f32v2 {
			static_cast<f32>(viewport.hoverTile->x),
			static_cast<f32>(viewport.hoverTile->y),
		}
		: f32v2 { -1.0e6f, -1.0e6f }
	);
	glUniform2f(glGetUniformLocation(program, "uHoverTile"), hover.x, hover.y);
	f32v3 const pivot = (
		viewport.focus ? viewport.focus->position : viewport.target
	);
	std::unordered_map<u64, u32>::const_iterator const found = (
		viewport.buildingTiles.find(impl_viewport_tile_key(pivot.x, pivot.z))
	);
	impl_viewport_uniform_f32(
		program, "uBuilding",
		found == viewport.buildingTiles.end()
		? 0.0f : static_cast<f32>(found->second)
	);
	impl_viewport_uniform_f32(program, "uNight", light.night);
	impl_viewport_uniform_f32(program, "uDim", skImplViewportDim);
	glUniform4f(
		glGetUniformLocation(program, "uSpillRect"),
		viewport.spillRect.x, viewport.spillRect.y,
		viewport.spillRect.z, viewport.spillRect.w
	);
	glActiveTexture(GL_TEXTURE1);
	glBindTexture(GL_TEXTURE_2D, viewport.spillTexture);
	glUniform1i(glGetUniformLocation(program, "uSpill"), 1);
	glActiveTexture(GL_TEXTURE0);
	glBindTexture(GL_TEXTURE_2D, viewport.shadowTexture);
	glUniform1i(glGetUniformLocation(program, "uShadow"), 0);
	impl_viewport_mesh_draw(viewport.scene);
	impl_viewport_mesh_draw(viewport.actors);
	impl_viewport_mesh_draw(viewport.bodies);

	// -- the parts of people behind something show as a flat silhouette, by
	//   drawing them again where the depth test is flipped
	glUniform1i(glGetUniformLocation(program, "uSilhouette"), 1);
	glDepthFunc(GL_GREATER);
	glDepthMask(GL_FALSE);
	// the far faces of a person would pass against their own near faces
	glEnable(GL_CULL_FACE);
	glCullFace(GL_FRONT);
	glEnable(GL_BLEND);
	glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
	impl_viewport_mesh_draw(viewport.actors);
	glDisable(GL_BLEND);
	glDisable(GL_CULL_FACE);
	glCullFace(GL_BACK);
	glDepthMask(GL_TRUE);
	glDepthFunc(GL_LESS);
	glUniform1i(glGetUniformLocation(program, "uSilhouette"), 0);
}

// writes the color target to the requested file as a binary ppm
static
auto impl_viewport_capture(csim::Viewport & viewport) -> void
{
	i32v2 const size = viewport.size;
	std::vector<u8> pixels(static_cast<usize>(size.x * size.y) * 4u);
	glBindFramebuffer(GL_FRAMEBUFFER, viewport.colorFbo);
	glReadPixels(
		0, 0, size.x, size.y, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data()
	);
	std::FILE * const file = std::fopen(viewport.capturePath.c_str(), "wb");
	if (file != nullptr) {
		std::fprintf(file, "P6\n%d %d\n255\n", size.x, size.y);
		for (i32 row = size.y - 1; row >= 0; --row) {
			for (i32 column = 0; column < size.x; ++column) {
				usize const at = static_cast<usize>(row * size.x + column) * 4u;
				std::fwrite(&pixels[at], 1u, 3u, file);
			}
		}
		std::fclose(file);
	}
	viewport.capturePath.clear();
	viewport.captureDone = true;
}

// renders the scene into the color target, leaving the state imgui expects
static
auto impl_viewport_draw(
	csim::Viewport & viewport,
	ImplViewportCamera const & camera
) -> void
{
	i32 previousFbo = 0;
	srat::array<i32, 4> previousView {};
	glGetIntegerv(GL_FRAMEBUFFER_BINDING, &previousFbo);
	glGetIntegerv(GL_VIEWPORT, previousView.ptr());
	bool const scissor = glIsEnabled(GL_SCISSOR_TEST) != GL_FALSE;
	glDisable(GL_SCISSOR_TEST);
	glEnable(GL_DEPTH_TEST);

	// -- sun, its shadow map is fitted around what the camera sees
	ImplViewportLight const light = impl_viewport_light(viewport);
	f32v3 const lightEye = (
		viewport.target + light.sunDir * skImplViewportSunDistance
	);
	f32m44 const lightView = (
		f32m44_lookat(lightEye, viewport.target, { 0.0f, 1.0f, 0.0f })
	);
	f32 const reach = std::hypot(
		camera.half.x, camera.half.y / std::sin(skImplViewportPitch)
	);
	f32m44 const lightViewProj = (
		f32m44_ortho({ reach, reach }, 1.0f, skImplViewportSunClipFar)
		* lightView
	);
	impl_viewport_draw_shadow(viewport, camera, lightViewProj);
	impl_viewport_draw_scene(viewport, camera, lightViewProj, light);
	if (viewport.samples > 1) {
		glBindFramebuffer(GL_READ_FRAMEBUFFER, viewport.msFbo);
		glBindFramebuffer(GL_DRAW_FRAMEBUFFER, viewport.colorFbo);
		glBlitFramebuffer(
			0, 0, viewport.size.x, viewport.size.y,
			0, 0, viewport.size.x, viewport.size.y,
			GL_COLOR_BUFFER_BIT, GL_NEAREST
		);
	}
	if (!viewport.capturePath.empty()) {
		impl_viewport_capture(viewport);
	}

	// -- restore
	glDisable(GL_DEPTH_TEST);
	glUseProgram(0);
	glBindVertexArray(0);
	glBindFramebuffer(GL_FRAMEBUFFER, static_cast<u32>(previousFbo));
	glViewport(
		previousView[0], previousView[1], previousView[2], previousView[3]
	);
	if (scissor) { glEnable(GL_SCISSOR_TEST); }
}

// paints the ground floor from above, one pixel a tile, higher boxes over
//   lower ones
static
auto impl_viewport_minimap_bake(
	csim::Viewport & viewport,
	srat::slice<csim::ViewportBox const> const boxes,
	f32v3 const lo,
	f32v3 const hi
) -> void
{
	f32 const tile = skImplViewportTileSize;
	i32v2 const origin {
		static_cast<i32>(std::floor(lo.x / tile)),
		static_cast<i32>(std::floor(lo.z / tile)),
	};
	i32v2 const tiles {
		static_cast<i32>(std::ceil(hi.x / tile)) - origin.x,
		static_cast<i32>(std::ceil(hi.z / tile)) - origin.y,
	};
	if (tiles.x <= 0 || tiles.y <= 0) { return; }
	std::vector<u32> order;
	for (usize index = 0u; index < boxes.size(); ++index) {
		if (boxes[index].min.y < viewport.levelHeight - 0.2f) {
			order.push_back(static_cast<u32>(index));
		}
	}
	std::ranges::stable_sort(
		order, [&](u32 const a, u32 const b) {
			return boxes[a].max.y < boxes[b].max.y;
		}
	);
	std::vector<u8> pixels(static_cast<usize>(tiles.x * tiles.y) * 4u, 0u);
	for (u32 const index : order) {
		csim::ViewportBox const & box = boxes[index];
		i32 const x = static_cast<i32>(std::floor(box.min.x / tile)) - origin.x;
		i32 const y = static_cast<i32>(std::floor(box.min.z / tile)) - origin.y;
		if (x < 0 || y < 0 || x >= tiles.x || y >= tiles.y) { continue; }
		usize const at = static_cast<usize>(y * tiles.x + x) * 4u;
		pixels[at + 0u] = static_cast<u8>(f32_clamp(box.color.x, 0, 1) * 255.0f);
		pixels[at + 1u] = static_cast<u8>(f32_clamp(box.color.y, 0, 1) * 255.0f);
		pixels[at + 2u] = static_cast<u8>(f32_clamp(box.color.z, 0, 1) * 255.0f);
		pixels[at + 3u] = 255u;
	}
	glBindTexture(GL_TEXTURE_2D, viewport.minimapTexture);
	glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
	glTexImage2D(
		GL_TEXTURE_2D, 0, GL_RGBA8, tiles.x, tiles.y, 0, GL_RGBA,
		GL_UNSIGNED_BYTE, pixels.data()
	);
	viewport.minimapOrigin = origin;
	viewport.minimapTiles = tiles;
}

// draws the minimap in the corner, with the people and the view on it, and
//   moves the camera to where it is clicked or dragged
static
auto impl_viewport_minimap_draw(
	csim::Viewport & viewport,
	ImplViewportCamera const & camera,
	ImVec2 const origin,
	ImVec2 const size
) -> void
{
	i32v2 const tiles = viewport.minimapTiles;
	if (tiles.x <= 0 || tiles.y <= 0) { return; }
	f32 const scale = skImplViewportMinimapSize / static_cast<f32>(
		std::max(tiles.x, tiles.y)
	);
	ImVec2 const mapSize {
		static_cast<f32>(tiles.x) * scale, static_cast<f32>(tiles.y) * scale
	};
	ImVec2 const min {
		origin.x + size.x - mapSize.x - 8.0f, origin.y + size.y - mapSize.y - 8.0f
	};
	ImDrawList * const drawList = ImGui::GetWindowDrawList();
	f32 const tile = skImplViewportTileSize;
	auto const toMap = [&](f32 const x, f32 const z) -> ImVec2 {
		return ImVec2(
			min.x + (x / tile - static_cast<f32>(viewport.minimapOrigin.x)) * scale,
			min.y + (z / tile - static_cast<f32>(viewport.minimapOrigin.y)) * scale
		);
	};
	drawList->AddRectFilled(
		ImVec2(min.x - 2.0f, min.y - 2.0f),
		ImVec2(min.x + mapSize.x + 2.0f, min.y + mapSize.y + 2.0f),
		IM_COL32(0, 0, 0, 150)
	);
	ImGui::SetCursorScreenPos(min);
	ImGui::Image(
		static_cast<ImTextureID>(viewport.minimapTexture), mapSize
	);
	if (
		ImGui::IsItemHovered() && ImGui::IsMouseDown(ImGuiMouseButton_Left)
	) {
		ImVec2 const mouse = ImGui::GetIO().MousePos;
		viewport.target.x = (
			(mouse.x - min.x) / scale + static_cast<f32>(viewport.minimapOrigin.x)
		) * tile;
		viewport.target.z = (
			(mouse.y - min.y) / scale + static_cast<f32>(viewport.minimapOrigin.y)
		) * tile;
		viewport.follow = false;
	}
	f32 const cut = impl_viewport_cut(viewport);
	for (csim::ViewportActor const & actor : viewport.actorList) {
		if (actor.position.y > cut) { continue; }
		drawList->AddCircleFilled(
			toMap(actor.position.x, actor.position.z), 2.0f,
			IM_COL32(255, 255, 255, 255)
		);
	}
	ImVec2 const at = toMap(viewport.target.x, viewport.target.z);
	f32 const reach = camera.half.x / tile * scale;
	drawList->AddRect(
		ImVec2(at.x - reach, at.y - reach), ImVec2(at.x + reach, at.y + reach),
		IM_COL32(255, 220, 80, 255)
	);
}

// draws the labels of the floors that are shown over the image
static
auto impl_viewport_labels_draw(
	csim::Viewport const & viewport,
	ImplViewportCamera const & camera,
	ImVec2 const origin,
	ImVec2 const size
) -> void
{
	ImDrawList * const drawList = ImGui::GetWindowDrawList();
	ImFont * const font = ImGui::GetFont();
	f32 const cut = impl_viewport_cut(viewport);
	drawList->PushClipRect(origin, origin + size, true);
	for (csim::ViewportLabel const & label : viewport.labels) {
		if (label.position.y > cut) { continue; }

		// -- orthographic, so the depth of the point doesn't matter
		f32v3 const at = label.position + f32v3 { 0.0f, label.lift, 0.0f };
		srat::array<f32, 16> const & m = camera.viewProj.m;
		f32 const x = m[0] * at.x + m[4] * at.y + m[8] * at.z + m[12];
		f32 const y = m[1] * at.x + m[5] * at.y + m[9] * at.z + m[13];
		ImVec2 const point {
			origin.x + (x * 0.5f + 0.5f) * size.x,
			origin.y + (1.0f - (y * 0.5f + 0.5f)) * size.y,
		};
		u32 const alpha = static_cast<u32>(label.alpha * 255.0f);

		// -- a circle for no text
		if (label.text.empty()) {
			f32 const pixels = label.radius * size.y / (2.0f * camera.half.y);
			drawList->AddCircle(
				point, pixels, IM_COL32(255, 210, 120, alpha)
			);
			continue;
		}

		// -- text in a box, centered above the point
		ImVec2 const extent = font->CalcTextSizeA(
			skImplViewportTextSize,
			FLT_MAX,
			0.0f,
			label.text.data(),
			label.text.data() + label.text.size()
		);
		ImVec2 const padding { 3.0f, 2.0f };
		ImVec2 const min = point - ImVec2(extent.x * 0.5f, extent.y) - padding;
		drawList->AddRectFilled(
			min, min + extent + padding * 2.0f, IM_COL32(0, 0, 0, 200), 3.0f
		);
		drawList->AddText(
			font,
			skImplViewportTextSize,
			min + padding,
			IM_COL32(255, 255, 255, alpha),
			label.text.data(),
			label.text.data() + label.text.size()
		);
	}
	drawList->PopClipRect();
}

// returns the nearest visible actor the ray goes through, with a little slack
//   around each so the thin figures are easy to hit
static
auto impl_viewport_pick_actor(
	csim::Viewport const & viewport,
	f32v3 const from,
	f32v3 const direction
) -> std::optional<u32>
{
	f32 const cut = impl_viewport_cut(viewport);
	f32 const half = skImplViewportActorWidth * 0.5f + 0.15f;
	f32 const top = skImplViewportActorBody + skImplViewportActorHead + 0.1f;
	std::optional<u32> best;
	f32 bestAlong = FLT_MAX;
	for (csim::ViewportActor const & actor : viewport.actorList) {
		if (actor.position.y > cut) { continue; }
		srat::array<f32, 3> const lo {{
			actor.position.x - half, actor.position.y, actor.position.z - half
		}};
		srat::array<f32, 3> const hi {{
			actor.position.x + half, actor.position.y + top,
			actor.position.z + half
		}};
		srat::array<f32, 3> const origin {{ from.x, from.y, from.z }};
		srat::array<f32, 3> const step {{
			direction.x, direction.y, direction.z
		}};
		f32 near = -FLT_MAX;
		f32 far = FLT_MAX;
		bool hit = true;
		for (usize axis = 0u; axis < 3u; ++axis) {
			if (std::abs(step[axis]) < 1e-6f) {
				if (origin[axis] < lo[axis] || origin[axis] > hi[axis]) {
					hit = false;
				}
				continue;
			}
			f32 const a = (lo[axis] - origin[axis]) / step[axis];
			f32 const b = (hi[axis] - origin[axis]) / step[axis];
			near = f32_max(near, f32_min(a, b));
			far = f32_min(far, f32_max(a, b));
		}
		if (!hit || near > far) { continue; }
		if (near < bestAlong) {
			bestAlong = near;
			best = actor.id;
		}
	}
	return best;
}

// handles the mouse over the image, which is drawn from origin and is size big
static
auto impl_viewport_input(
	csim::Viewport & viewport,
	ImplViewportCamera const & camera,
	ImVec2 const origin,
	ImVec2 const size
) -> void
{
	ImGuiIO const & io = ImGui::GetIO();

	// -- zoom
	f32 const zoom = viewport.zoom * std::pow(0.9f, io.MouseWheel);
	viewport.zoom = f32_clamp(
		zoom, skImplViewportZoomMin, skImplViewportZoomMax
	);

	// -- yaw is free, dragging the middle button turns the view
	if (ImGui::IsMouseDown(ImGuiMouseButton_Middle)) {
		viewport.yaw -= io.MouseDelta.x * skImplViewportYawPerPixel;
	}

	// -- pan with the arrow keys along the ground, as seen from the camera
	f32v2 const forward = { camera.forward.x, camera.forward.z };
	f32v2 const right = { camera.right.x, camera.right.z };
	f32v2 pan { 0.0f, 0.0f };
	if (ImGui::IsKeyDown(ImGuiKey_UpArrow)) { pan = pan + forward; }
	if (ImGui::IsKeyDown(ImGuiKey_DownArrow)) { pan = pan - forward; }
	if (ImGui::IsKeyDown(ImGuiKey_RightArrow)) { pan = pan + right; }
	if (ImGui::IsKeyDown(ImGuiKey_LeftArrow)) { pan = pan - right; }
	f32 const step = (
		viewport.zoom * skImplViewportPanSpeed * io.DeltaTime
	);
	viewport.target.x += pan.x * step;
	viewport.target.z += pan.y * step;
	if (pan.x != 0.0f || pan.y != 0.0f) { viewport.follow = false; }

	// -- w and s show a floor higher or lower
	i32 const floors = (
		(ImGui::IsKeyPressed(ImGuiKey_W, false) ? 1 : 0)
		- (ImGui::IsKeyPressed(ImGuiKey_S, false) ? 1 : 0)
	);
	if (floors != 0) {
		viewport.level = impl_viewport_level_clamp(
			viewport, viewport.level + floors
		);
		viewport.follow = false;
	}

	// -- dragging the right button grabs the ground and moves it along
	ImVec2 const grabbed = (
		ImVec2(
			io.MousePos.x - io.MouseClickedPos[ImGuiMouseButton_Right].x,
			io.MousePos.y - io.MouseClickedPos[ImGuiMouseButton_Right].y
		)
	);
	f32 const grabbedLength = std::hypot(grabbed.x, grabbed.y);
	if (
		ImGui::IsMouseDown(ImGuiMouseButton_Right)
		&& grabbedLength > skImplViewportClickSlop
	) {
		viewport.follow = false;
		f32 const perPixel = 2.0f * camera.half.y / size.y;
		f32v2 const ahead = {
			camera.forward.x / std::cos(skImplViewportPitch),
			camera.forward.z / std::cos(skImplViewportPitch),
		};
		f32 const aheadPerPixel = perPixel / std::sin(skImplViewportPitch);
		viewport.target.x -= (
			camera.right.x * io.MouseDelta.x * perPixel
			- ahead.x * io.MouseDelta.y * aheadPerPixel
		);
		viewport.target.z -= (
			camera.right.z * io.MouseDelta.x * perPixel
			- ahead.y * io.MouseDelta.y * aheadPerPixel
		);
	}

	// -- the cursor's ray, orthographic so every ray points the same way
	f32v2 const ndc {
		(io.MousePos.x - origin.x) / size.x * 2.0f - 1.0f,
		1.0f - (io.MousePos.y - origin.y) / size.y * 2.0f,
	};
	f32v3 const from = (
		camera.eye
		+ camera.right * (ndc.x * camera.half.x)
		+ camera.up * (ndc.y * camera.half.y)
	);
	std::optional<u32> const over = (
		impl_viewport_pick_actor(viewport, from, camera.forward)
	);
	viewport.hoverActor = over;
	f32 const floorY = static_cast<f32>(viewport.level) * viewport.levelHeight;
	if (camera.forward.y < -1e-4f) {
		f32 const along = (floorY - from.y) / camera.forward.y;
		f32v3 const at = from + camera.forward * along;
		f32 const tile = skImplViewportTileSize;
		if (!over) {
			viewport.hoverTile = i32v2 {
				static_cast<i32>(std::floor(at.x / tile)),
				static_cast<i32>(std::floor(at.z / tile)),
			};
		}
	}

	// -- releasing without having dragged picks, a person or else the ground
	if (!ImGui::IsMouseReleased(ImGuiMouseButton_Right)) { return; }
	if (grabbedLength > skImplViewportClickSlop) { return; }
	if (camera.forward.y < -1e-4f) {
		f32 const along = -from.y / camera.forward.y;
		viewport.pick = from + camera.forward * along;
		viewport.hasPick = true;
	}
	viewport.picked = over;
}

// -----------------------------------------------------------------------------
// -- viewport
// -----------------------------------------------------------------------------

auto csim::viewport_create(ViewportLoader const loader) -> Viewport *
{
	if (gladLoadGLLoader(reinterpret_cast<GLADloadproc>(loader)) == 0) {
		return nullptr;
	}
	Viewport * const viewport = new Viewport {};
	viewport->levelHeight = 1.0f;
	viewport->yaw = 0.7853982f;
	viewport->zoom = 8.0f;
	viewport->dayFraction = 0.5f;
	viewport->fogDensity = 0.004f;
	viewport->fog = true;
	glGetIntegerv(GL_MAX_SAMPLES, &viewport->samplesMax);
	viewport->samples = std::min(4, viewport->samplesMax);
	viewport->sceneProgram = impl_viewport_program(
		skImplViewportSceneVert, skImplViewportSceneFrag
	);
	viewport->depthProgram = impl_viewport_program(
		skImplViewportDepthVert, skImplViewportDepthFrag
	);

	// -- meshes, filled by the scene and the actors
	viewport->scene = impl_viewport_mesh_create();
	viewport->actors = impl_viewport_mesh_create();
	viewport->bodies = impl_viewport_mesh_create();

	// -- shadow target, nearest sampling keeps the edges sharp
	glGenTextures(1, &viewport->minimapTexture);
	glBindTexture(GL_TEXTURE_2D, viewport->minimapTexture);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
	glGenTextures(1, &viewport->spillTexture);
	glBindTexture(GL_TEXTURE_2D, viewport->spillTexture);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	glGenTextures(1, &viewport->shadowTexture);
	glBindTexture(GL_TEXTURE_2D, viewport->shadowTexture);
	glTexImage2D(
		GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, skImplViewportShadowSize,
		skImplViewportShadowSize, 0, GL_DEPTH_COMPONENT, GL_FLOAT, nullptr
	);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	glTexParameteri(
		GL_TEXTURE_2D, GL_TEXTURE_COMPARE_MODE, GL_COMPARE_REF_TO_TEXTURE
	);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_FUNC, GL_LEQUAL);
	glGenFramebuffers(1, &viewport->shadowFbo);
	glBindFramebuffer(GL_FRAMEBUFFER, viewport->shadowFbo);
	glFramebufferTexture2D(
		GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D,
		viewport->shadowTexture, 0
	);
	glDrawBuffer(GL_NONE);
	glReadBuffer(GL_NONE);

	// -- color target, sized by the panel
	glGenTextures(1, &viewport->colorTexture);
	glBindTexture(GL_TEXTURE_2D, viewport->colorTexture);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	glGenRenderbuffers(1, &viewport->depthBuffer);
	glGenRenderbuffers(1, &viewport->msColor);
	glGenRenderbuffers(1, &viewport->msDepth);
	glGenFramebuffers(1, &viewport->msFbo);
	glGenFramebuffers(1, &viewport->colorFbo);
	impl_viewport_resize(*viewport, { 16, 16 });
	glBindFramebuffer(GL_FRAMEBUFFER, viewport->colorFbo);
	glFramebufferTexture2D(
		GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D,
		viewport->colorTexture, 0
	);
	glFramebufferRenderbuffer(
		GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER,
		viewport->depthBuffer
	);
	glBindFramebuffer(GL_FRAMEBUFFER, viewport->msFbo);
	glFramebufferRenderbuffer(
		GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER,
		viewport->msColor
	);
	glFramebufferRenderbuffer(
		GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER,
		viewport->msDepth
	);
	glBindFramebuffer(GL_FRAMEBUFFER, 0);
	return viewport;
}

auto csim::viewport_destroy(Viewport * const viewport) -> void
{
	if (viewport == nullptr) { return; }
	glDeleteProgram(viewport->sceneProgram);
	glDeleteProgram(viewport->depthProgram);
	impl_viewport_mesh_destroy(viewport->scene);
	impl_viewport_mesh_destroy(viewport->actors);
	impl_viewport_mesh_destroy(viewport->bodies);
	glDeleteFramebuffers(1, &viewport->shadowFbo);
	glDeleteFramebuffers(1, &viewport->colorFbo);
	glDeleteTextures(1, &viewport->minimapTexture);
	glDeleteTextures(1, &viewport->spillTexture);
	glDeleteTextures(1, &viewport->shadowTexture);
	glDeleteTextures(1, &viewport->colorTexture);
	glDeleteRenderbuffers(1, &viewport->depthBuffer);
	glDeleteRenderbuffers(1, &viewport->msColor);
	glDeleteRenderbuffers(1, &viewport->msDepth);
	glDeleteFramebuffers(1, &viewport->msFbo);
	delete viewport;
}

auto csim::viewport_samples_set(Viewport & viewport, i32 const samples) -> void
{
	viewport.samples = std::clamp(samples, 1, std::max(1, viewport.samplesMax));
}

auto csim::viewport_samples(Viewport const & viewport) -> i32
{
	return viewport.samples;
}

auto csim::viewport_samples_max(Viewport const & viewport) -> i32
{
	return viewport.samplesMax;
}

auto csim::viewport_fog_set(Viewport & viewport, bool const fog) -> void
{
	viewport.fog = fog;
}

auto csim::viewport_fog(Viewport const & viewport) -> bool
{
	return viewport.fog;
}

auto csim::viewport_hovered(Viewport const & viewport) -> std::optional<u32>
{
	return viewport.hoverActor;
}

auto csim::viewport_scene_set(
	Viewport & viewport,
	srat::slice<ViewportBox const> const boxes
) -> void
{
	std::vector<ImplViewportVertex> vertices;
	f32v3 lo { FLT_MAX, FLT_MAX, FLT_MAX };
	f32v3 hi { -FLT_MAX, -FLT_MAX, -FLT_MAX };
	for (usize index = 0u; index < boxes.size(); ++index) {
		ViewportBox const & box = boxes[index];
		impl_viewport_box(
			vertices, box.min, box.max, box.color, box.faces,
			{ box.outward.x, box.outward.y, box.wall ? 1.0f : 0.0f },
			box.indoor, box.building
		);
		lo = {
			f32_min(lo.x, box.min.x),
			f32_min(lo.y, box.min.y),
			f32_min(lo.z, box.min.z),
		};
		hi = {
			f32_max(hi.x, box.max.x),
			f32_max(hi.y, box.max.y),
			f32_max(hi.z, box.max.z),
		};
	}
	impl_viewport_mesh_set(viewport.scene, vertices);
	viewport.buildingTiles.clear();
	for (usize index = 0u; index < boxes.size(); ++index) {
		ViewportBox const & box = boxes[index];
		if (box.building == 0u) { continue; }
		viewport.buildingTiles[
			impl_viewport_tile_key(box.min.x + 0.01f, box.min.z + 0.01f)
		] = box.building;
	}
	if (boxes.size() > 0u) {
		viewport.sceneLow = lo.y;
		viewport.sceneHigh = hi.y;
		impl_viewport_spill_bake(viewport, boxes, lo, hi);
		impl_viewport_minimap_bake(viewport, boxes, lo, hi);
	}
	if (!viewport.hasScene && boxes.size() > 0u) {
		viewport.target = (lo + hi) * 0.5f;
		viewport.target.y = lo.y;
		viewport.hasScene = true;
	}
}

auto csim::viewport_actors_set(
	Viewport & viewport,
	srat::slice<ViewportActor const> const actors
) -> void
{
	std::vector<ImplViewportVertex> vertices;
	for (usize index = 0u; index < actors.size(); ++index) {
		impl_viewport_actor(
			vertices, actors[index],
			viewport.hoverActor && *viewport.hoverActor == actors[index].id
		);
	}
	impl_viewport_mesh_set(viewport.actors, vertices);
	viewport.actorList.assign(actors.begin(), actors.end());
}

auto csim::viewport_bodies_set(
	Viewport & viewport,
	srat::slice<ViewportBody const> const bodies
) -> void
{
	std::vector<ImplViewportVertex> vertices;
	for (usize index = 0u; index < bodies.size(); ++index) {
		impl_viewport_body(vertices, bodies[index]);
	}
	impl_viewport_mesh_set(viewport.bodies, vertices);
}

auto csim::viewport_labels_set(
	Viewport & viewport,
	srat::slice<ViewportLabel const> const labels
) -> void
{
	viewport.labels.assign(labels.begin(), labels.end());
}

auto csim::viewport_level_height_set(
	Viewport & viewport,
	f32 const height
) -> void
{
	viewport.levelHeight = height;
}

auto csim::viewport_time_set(
	Viewport & viewport,
	f32 const dayFraction
) -> void
{
	viewport.dayFraction = dayFraction;
}

auto csim::viewport_level_set(Viewport & viewport, i32 const level) -> void
{
	viewport.level = impl_viewport_level_clamp(viewport, level);
}

auto csim::viewport_picked_take(Viewport & viewport) -> std::optional<u32>
{
	std::optional<u32> const picked = viewport.picked;
	viewport.picked.reset();
	return picked;
}

auto csim::viewport_capture_request(
	Viewport & viewport,
	std::string const & path
) -> void
{
	viewport.capturePath = path;
	viewport.captureDone = false;
}

auto csim::viewport_capture_done(Viewport const & viewport) -> bool
{
	return viewport.captureDone;
}

auto csim::viewport_focus_set(
	Viewport & viewport,
	std::optional<ViewportFocus> const focus
) -> void
{
	viewport.focus = focus;
}

auto csim::viewport_panel(Viewport & viewport) -> void
{
	ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
	bool const open = ImGui::Begin("Play");
	ImGui::PopStyleVar();
	if (!open) {
		ImGui::End();
		return;
	}
	ImVec2 const avail = ImGui::GetContentRegionAvail();
	bool const capture = !viewport.capturePath.empty();
	i32v2 const size = (
		capture
		? i32v2 { 1280, 800 }
		: i32v2 {
			std::max(static_cast<i32>(avail.x), 16),
			std::max(static_cast<i32>(avail.y), 16),
		}
	);
	ImVec2 const imageSize {
		static_cast<f32>(size.x), static_cast<f32>(size.y)
	};
	impl_viewport_resize(viewport, size);
	if (viewport.follow && viewport.focus) {
		viewport.target = viewport.focus->position;
		viewport.level = viewport.focus->level;
	}
	viewport.level = impl_viewport_level_clamp(viewport, viewport.level);
	ImplViewportCamera const camera = impl_viewport_camera(
		viewport, imageSize.x / imageSize.y
	);
	impl_viewport_draw(viewport, camera);

	ImVec2 const origin = ImGui::GetCursorScreenPos();
	ImGui::Image(
		static_cast<ImTextureID>(viewport.colorTexture),
		imageSize,
		ImVec2(0.0f, 1.0f),
		ImVec2(1.0f, 0.0f)
	);
	viewport.hoverActor.reset();
	viewport.hoverTile.reset();
	if (ImGui::IsItemHovered()) {
		impl_viewport_input(viewport, camera, origin, imageSize);
	}
	impl_viewport_labels_draw(viewport, camera, origin, imageSize);
	impl_viewport_minimap_draw(viewport, camera, origin, imageSize);
	ImGui::SetCursorScreenPos(ImVec2(origin.x + 8.0f, origin.y + 8.0f));
	ImGui::Text("floor %d (w/s)", viewport.level);
	ImGui::BeginDisabled(!viewport.focus.has_value());
	ImGui::SetCursorScreenPos(ImVec2(origin.x + 8.0f, origin.y + 28.0f));
	ImGui::Checkbox("follow", &viewport.follow);
	ImGui::SameLine();
	if (ImGui::Button("go to") && viewport.focus) {
		viewport.target = viewport.focus->position;
		viewport.level = viewport.focus->level;
	}
	ImGui::EndDisabled();
	if (viewport.hasPick) {
		ImGui::SetCursorScreenPos(ImVec2(origin.x + 8.0f, origin.y + 56.0f));
		ImGui::Text("pick %.2f %.2f", viewport.pick.x, viewport.pick.z);
	}
	ImGui::End();
}
