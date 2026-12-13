#include <viewport/viewport.hpp>

#include <srat/core-array.hpp>
#include <srat/core-math.hpp>
#include <srat/core-types.hpp>

#include <glad/glad.h>
#include <imgui.h>

#include <algorithm>
#include <cfloat>
#include <chrono>
#include <cmath>
#include <numbers>
#include <cstdio>
#include <optional>
#include <string>
#include <string_view>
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
out vec3 vNormal;
out vec3 vColor;
out vec3 vWorld;
out vec3 vWall;
out float vIndoor;
// the same for a whole face, never blended, as its exact value picks the
//   pattern
flat out float vBuilding;
void main()
{
	vBuilding = aBuilding;
	vNormal = aNormal;
	vColor = aColor;
	vWorld = aPos;
	vWall = aWall;
	vIndoor = aIndoor;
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
flat in float vBuilding;
uniform sampler2DArrayShadow uShadow;
uniform mat4 uLightViewProj[3];
uniform float uCascadeBias[3];
uniform int uCascades;
uniform float uShadowTexel;
uniform float uShadowBias;
uniform int uShadowTaps;
uniform float uShadowRadius;
uniform sampler2D uNoise;
uniform int uShadowOn;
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
uniform vec3 uSelf;
uniform vec4 uAura;
uniform int uSelfHide;
uniform int uGlass;
uniform float uGlassAlpha;
uniform vec3 uEye;
uniform float uWet;
// negative in first person, where the distance decides
uniform float uGrainFade;
out vec4 oColor;

float hash(vec2 p)
{
	return fract(sin(dot(p, vec2(127.1, 311.7))) * 43758.5453);
}

float valueNoise(vec2 p)
{
	vec2 i = floor(p);
	vec2 f = fract(p);
	f = f * f * (3.0 - 2.0 * f);
	return mix(
		mix(hash(i), hash(i + vec2(1.0, 0.0)), f.x),
		mix(hash(i + vec2(0.0, 1.0)), hash(i + vec2(1.0, 1.0)), f.x),
		f.y
	);
}

// a multiplier on the base colour, the pattern follows the building so that
// neighbours differ; it is sized in metres and fades out with distance
float surfaceGrain(
	vec3 world, vec3 n, float building, float dist, float texel
)
{
	float seed = hash(vec2(building, 3.7));
	float kind = floor(seed * 3.0);
	float shift = 0.9 + 0.2 * hash(vec2(building, 9.1));
	float fade = uGrainFade >= 0.0
		? uGrainFade : 1.0 - smoothstep(8.0, 30.0, dist);
	// the finest lines are a few centimeters, so they go once a pixel
	//   covers more than a fraction of that, or they shimmer
	fade *= 1.0 - smoothstep(0.012, 0.03, texel);
	float grain = 0.0;
	if (n.y > 0.5) {
		// roof shingles in offset rows
		float row = floor(world.z / 0.25);
		float col = floor(world.x / 0.4 + 0.5 * mod(row, 2.0));
		float edge = smoothstep(0.0, 0.08, fract(world.z / 0.25));
		grain = (hash(vec2(col, row)) - 0.5) * 0.18 - (1.0 - edge) * 0.12;
	}
	else {
		vec2 face = abs(n.x) > abs(n.z)
			? vec2(world.z, world.y) : vec2(world.x, world.y);
		if (kind < 1.0) {
			// brick in running bond
			float row = floor(face.y / 0.075);
			float col = floor(face.x / 0.22 + 0.5 * mod(row, 2.0));
			float mortar = (
				step(fract(face.y / 0.075), 0.1)
				+ step(fract(face.x / 0.22 + 0.5 * mod(row, 2.0)), 0.06)
			);
			grain = (hash(vec2(col, row)) - 0.5) * 0.22 - min(mortar, 1.0) * 0.14;
		}
		else if (kind < 2.0) {
			// horizontal boards
			float board = floor(face.y / 0.14);
			float seam = step(fract(face.y / 0.14), 0.07);
			grain = (hash(vec2(board, 1.0)) - 0.5) * 0.14 - seam * 0.12
				+ (valueNoise(vec2(face.x * 3.0, board)) - 0.5) * 0.08;
		}
		else {
			// plaster mottling
			grain = (valueNoise(face * 6.0) - 0.5) * 0.16
				+ (valueNoise(face * 23.0) - 0.5) * 0.06;
		}
		// grime gathers toward the ground
		grain -= exp(-max(world.y, 0.0) * 3.0) * 0.12;
	}
	return shift * (1.0 + grain * fade);
}

void main()
{
	float texel = (
		length(dFdx(vWorld)) + length(dFdy(vWorld))
	) * 0.5;
	if (hidden(vWorld, vWall)) { discard; }
	if (uSelfHide == 1 && distance(vWorld.xz, uSelf.xy) < uSelf.z) {
		discard;
	}
	if (uGlass != 0) {
		// a pane takes the sun on its face, and glows from the lamps within
		// at night
		vec3 n = normalize(vNormal);
		if (!gl_FrontFacing) { n = -n; }
		float sun = max(dot(n, uSunDir), 0.0);
		vec3 tint = vColor * (uAmbient + uSunColor * sun * 0.6);
		tint += vec3(1.0, 0.78, 0.5) * uNight * 0.45;
		float low = exp(-max(vWorld.y, 0.0) * 0.35);
		float fog = 1.0 - exp(-uFogDensity * uViewDepth * low);
		float alpha = uGlassAlpha;
		// footprints fade out in the alpha they are given, outlines are flat
		if (uGlass == 2) {
			tint = vColor * (uAmbient + uSunColor * 0.35);
			alpha = vIndoor * 0.5;
		}
		if (uGlass == 3) {
			tint = vColor;
			alpha = 1.0;
		}
		oColor = vec4(mix(tint, uFogColor, fog), alpha);
		return;
	}
	if (uSilhouette == 1) {
		// only people on the shown floor, those below stay hidden by it
		if (vWorld.y < uFloorY - 0.05) { discard; }
		oColor = vec4(mix(vColor, vec3(1.0), 0.35), 0.55);
		return;
	}
	vec3 n = normalize(vNormal);
	if (!gl_FrontFacing) { n = -n; }
	vec3 color;
	if (vIndoor > 0.5) {
		color = vColor * uInterior * (0.75 + 0.25 * (n.y * 0.5 + 0.5));
		if (vBuilding > 0.5 && abs(vBuilding - uBuilding) > 0.5) {
			color *= uDim;
		}
	}
	else {
		// the nearest cascade that holds the point is the sharpest one
		vec3 uvz = vec3(0.0);
		int layer = -1;
		for (int c = 0; c < uCascades; c++) {
			vec4 at = uLightViewProj[c] * vec4(vWorld, 1.0);
			vec3 p = at.xyz / at.w * 0.5 + 0.5;
			if (p.x > 0.03 && p.x < 0.97 && p.y > 0.03 && p.y < 0.97) {
				uvz = p;
				layer = c;
				break;
			}
		}
		float lit = 1.0;
		if (layer >= 0) {
			// the taps spiral out and turn by blue noise per pixel, so the
			// banding that is left is fine grained
			ivec2 cell = ivec2(gl_FragCoord.xy) & 63;
			float turn = texelFetch(uNoise, cell, 0).r * 6.2831853;
			lit = 0.0;
			for (int i = 0; i < uShadowTaps; i++) {
				float r = sqrt((float(i) + 0.5) / float(uShadowTaps));
				float a = float(i) * 2.3999632 + turn;
				vec2 off = vec2(cos(a), sin(a)) * r * uShadowRadius;
				vec2 at = uvz.xy + off * uShadowTexel;
				float bias = uShadowBias * uCascadeBias[layer];
				lit += texture(uShadow, vec4(at, float(layer), uvz.z - bias));
			}
			lit /= float(uShadowTaps);
		}
		if (uShadowOn == 0) { lit = 1.0; }
		float diffuse = max(dot(n, uSunDir), 0.0) * lit;
		vec3 albedo = vColor;
		if (vBuilding > 0.5 && vWorld.y > 0.02) {
			// whole, so that every pixel of a building hashes the same seed
			float building = floor(vBuilding + 0.5);
			albedo *= surfaceGrain(
				vWorld, n, building, distance(vWorld, uEye), texel
			);
		}
		color = albedo * (uAmbient + uSunColor * diffuse);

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

	// the selected person stands in a green glow on the ground
	if (uAura.w > 0.5 && vNormal.y > 0.5 && abs(vWorld.y - uAura.y) < 0.3) {
		float away = distance(vWorld.xz, uAura.xz);
		float disc = 1.0 - smoothstep(0.35, 0.8, away);
		float ring = 1.0 - smoothstep(0.0, 0.07, abs(away - 0.7));
		float glow = clamp(disc * 0.45 + ring * 0.55, 0.0, 1.0);
		color = mix(color, vec3(0.25, 0.95, 0.4), glow);
	}
	// wet streets darken, with puddles in the low spots that reflect the sky
	if (uWet > 0.0 && vNormal.y > 0.9 && vWorld.y < 0.2 && vIndoor < 0.5) {
		float v = (
			valueNoise(vWorld.xz * 1.3) * 0.7
			+ valueNoise(vWorld.xz * 4.1) * 0.3
		);
		float puddle = smoothstep(1.0 - uWet * 0.8, 1.0 - uWet * 0.8 + 0.1, v);
		vec3 toEye = normalize(uEye - vWorld);
		float fresnel = 0.04 + 0.96 * pow(1.0 - max(toEye.y, 0.0), 5.0);
		vec3 mirrored = reflect(-toEye, vec3(0.0, 1.0, 0.0));
		vec3 sky = (
			uFogColor * (uAmbient * 0.5 + 0.5)
			+ uSunColor * pow(max(dot(mirrored, uSunDir), 0.0), 96.0) * 0.6
		);
		color *= 1.0 - 0.2 * uWet;
		// asphalt is told by its colour, which is flat; there the water is
		// a dark film that only catches a little of the sky
		float road = 1.0 - smoothstep(
			0.015, 0.03, distance(vColor, vec3(0.24, 0.24, 0.26))
		);
		vec3 water = mix(sky, vec3(0.02, 0.03, 0.04), 0.7);
		vec3 wetRoad = mix(color * 0.45, water, puddle * (0.3 + 0.5 * fresnel));
		vec3 wetOther = mix(
			color * 0.6, sky, puddle * (0.25 + 0.6 * fresnel)
		);
		color = mix(wetOther, wetRoad, road);
	}
	float low = exp(-max(vWorld.y, 0.0) * 0.35);
	float fog = 1.0 - exp(-uFogDensity * uViewDepth * low);
	oColor = vec4(mix(color, uFogColor, fog), 1.0);
}
)";

// a gradient from the horizon up, drawn behind everything as one triangle. a
// view that looks straight along a direction has one for each pixel, and the
// isometric one fades with the height on screen instead
static constexpr char const * skImplViewportSkyVert = R"(
out vec2 vNdc;
void main()
{
	vec2 corner = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2));
	vNdc = corner * 2.0 - 1.0;
	gl_Position = vec4(vNdc, 1.0, 1.0);
}
)";

static constexpr char const * skImplViewportSkyFrag = R"(
in vec2 vNdc;
uniform vec3 uHorizon;
uniform vec3 uZenith;
uniform vec3 uForward;
uniform vec3 uRight;
uniform vec3 uUp;
uniform vec2 uTan;
uniform int uPerspective;
out vec4 oColor;
void main()
{
	float t = vNdc.y * 0.25 + 0.25;
	if (uPerspective == 1) {
		vec3 ray = normalize(
			uForward + uRight * (vNdc.x * uTan.x) + uUp * (vNdc.y * uTan.y)
		);
		t = pow(clamp(ray.y, 0.0, 1.0), 0.55);
	}
	oColor = vec4(mix(uHorizon, uZenith, t), 1.0);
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

// how quickly the view turns to where the person faces, per second
static constexpr f32 skImplViewportTurnRate = 10.0f;
static constexpr i32 skImplViewportNoiseSize = 64;
// how the sky tints from the horizon up to the top of the view
static constexpr f32v3 skImplViewportZenith = { 0.62f, 0.78f, 1.0f };
// footprints, left every so far a person walks and fading after a while
static constexpr f32 skImplViewportStride = 0.55f;
static constexpr f32 skImplViewportPrintLife = 25.0f;
static constexpr usize skImplViewportPrintMax = 600u;
static constexpr f32 skImplViewportWetDefault = 0.3f;
// how far the outline of a person stands off their body
static constexpr f32 skImplViewportOutline = 0.03f;
// people stand a little above the floor so their feet do not z fight with it
static constexpr f32 skImplViewportActorLift = 0.012f;
// how opaque a window pane is
static constexpr f32 skImplViewportGlassAlpha = 0.28f;
// side of the square shadow map in texels
static constexpr i32 skImplViewportShadowSize = 2048;
static constexpr i32 skImplViewportShadowSizeMin = 512;
static constexpr i32 skImplViewportShadowSizeMax = 4096;
// the first person view splits the shadow map into cascades of growing reach
static constexpr i32 skImplViewportCascades = 3;
static constexpr f32 skImplViewportCascadeReach[] = { 6.0f, 18.0f, 40.0f };
static constexpr f32 skImplViewportShadowBias = 0.0015f;
// default angle the view looks down at, in radians, 45 degrees (true
//   isometric would be atan(1 / sqrt(2)))
static constexpr f32 skImplViewportPitch = 0.7853982f;
// limits of the angle, in degrees
static constexpr f32 skImplViewportPitchMin = 20.0f;
static constexpr f32 skImplViewportPitchMax = 85.0f;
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
// how dark the rooms of the buildings the focus isn't in are made, which is
// all of them when it is outside
static constexpr f32 skImplViewportDim = 0.5f;
// size of the minimap on screen in pixels along a side
static constexpr f32 skImplViewportMinimapSize = 200.0f;
// how many tiles across the minimap shows
static constexpr f32 skImplViewportMinimapSpan = 200.0f;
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
// radius around a person left out of the picture, in world units
static constexpr f32 skImplViewportSelfRadius = 0.35f;
// height of the eyes of a person above their feet, in world units
static constexpr f32 skImplViewportEyeHeight = 1.55f;
// closest thing drawn in the perspective views
static constexpr f32 skImplViewportNear = 0.05f;
// radius of the shadow map around the eyes, and how far text is shown
static constexpr f32 skImplViewportFirstReach = 40.0f;
static constexpr f32 skImplViewportFirstText = 30.0f;
// limits of the sliders of the first person view
static constexpr f32 skImplViewportFovMin = 40.0f;
static constexpr f32 skImplViewportFovMax = 120.0f;
static constexpr f32 skImplViewportThirdHeightMax = 15.0f;
static constexpr f32 skImplViewportThirdDistanceMax = 25.0f;
// radians of the head turned per pixel the mouse drags, and how far it tilts
static constexpr f32 skImplViewportLookPerPixel = 0.004f;
static constexpr f32 skImplViewportLookPitchMax = 1.4f;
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

struct ImplViewportActorRange {
	u32 id;
	i32 first;
	i32 count;
};

struct ImplViewportPrint {
	f32v3 at;
	f32v2 direction;
	f32 born;
};

// where a person last left a footprint, and which foot is next
struct ImplViewportStride {
	f32v3 last;
	bool right;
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
	// half the size of the view in world units, for the orthographic one
	f32v2 half;
	// how much the view stretches the height of what is in front of it, so
	//   the size on screen of a length is length * scaleY / depth * height / 2
	f32 scaleY;
};

// color and depth the scene is drawn into, one for each panel
struct ImplViewportTarget {
	// sample count the targets were last allocated with
	i32 samplesApplied;
	// drawn into msFbo and resolved into colorFbo when multisampled
	u32 msFbo;
	u32 msColor;
	u32 msDepth;
	u32 colorFbo;
	u32 colorTexture;
	u32 depthBuffer;
	i32v2 size;
};

// everything that differs between the ways the scene is drawn
struct ImplViewportPass {
	ImplViewportCamera camera;
	// what is cut away, see the hidden function of the shaders
	f32 cutY;
	f32 floorY;
	f32 waist;
	f32v3 pivot;
	// the sun's shadow map is fitted around a point
	f32v3 shadowCenter;
	f32 shadowReach;
	bool cascaded;
	// how dark the rooms of other buildings are made, 1 for not at all
	f32 dim;
	// people behind walls show as silhouettes
	bool silhouette;
	// the tile under the cursor is lit
	bool hover;
	// a person left out of the picture, such as the one looking
	bool hasSelf;
	std::optional<u32> selfActor;
	f32v2 selfAt;
};

static constexpr u32 skImplViewportLowerLeft = 0x8CA1u;
static constexpr u32 skImplViewportZeroToOne = 0x935Fu;
static constexpr u32 skImplViewportMinusOneToOne = 0x935Eu;
using ImplViewportClipControl = void (*)(u32 const, u32 const);

struct csim::Viewport {
	// depth runs from 1 at the near plane to 0, when the GPU can do it
	bool reverseZ;
	ImplViewportClipControl clipControl;
	// -- camera
	f32v3 target;
	// turn around the up axis, in radians
	f32 yaw;
	// angle the view looks down at, in radians
	f32 pitch;
	// half the height of the view in world units
	f32 zoom;

	// -- floors
	f32 levelHeight;
	// floor shown on top, everything above is cut away
	i32 level;
	// lowest and highest height of the scene
	f32 sceneLow;
	f32 sceneHigh;

	// -- sun
	// from 0 to 1, midnight being 0
	f32 dayFraction;
	f32 fogDensity;
	bool fog;

	// -- multisampling
	i32 samples;
	i32 samplesMax;

	// -- scene
	u32 sceneProgram;
	u32 depthProgram;
	u32 skyProgram;
	u32 skyVao;
	// boxes that stay put
	ImplViewportMesh scene;
	// actors, rebuilt as they move
	ImplViewportMesh actors;
	// vehicles, rebuilt as they move
	ImplViewportMesh bodies;
	// the panes of windows, blended over the rest
	ImplViewportMesh glass;
	// the panes of vehicle windows, rebuilt as they move
	ImplViewportMesh bodyGlass;
	ImplViewportMesh printMesh;
	ImplViewportMesh outlineMesh;
	std::vector<ImplViewportPrint> prints;
	std::unordered_map<u32, ImplViewportStride> strides;
	f32 wet;
	std::vector<csim::ViewportLabel> labels;
	std::vector<csim::ViewportLabel> labelsFirst;
	bool firstActive;
	std::unordered_map<u32, u8> highlights;
	std::string status;
	std::string say;
	// set once the camera has been centered on a scene
	bool hasScene;

	// -- targets
	u32 shadowFbo;
	u32 shadowTexture;
	i32 shadowSize;
	bool shadowOn;
	// 0 is a hard edge, 1 and 2 widen the filter to 3x3 and 5x5
	i32 shadowSoft;
	f32 shadowRadius;
	u32 noiseTexture;
	f32 shadowBias;
	ImplViewportTarget iso;
	ImplViewportTarget first;

	// -- first person, from what the view is of
	csim::ViewportView view;
	// vertical field of view in degrees
	f32 fov;
	// behind the person instead of at their eyes, with the height of the
	//   camera and how far back it is
	bool thirdPerson;
	f32 thirdHeight;
	f32 thirdDistance;
	// turn and tilt of the head away from where the person faces, in radians
	f32 lookYaw;
	f32 lookPitch;
	// where the person last faced, kept while they have no direction
	// the feet of the selected person, which stand in a glow
	f32v3 aura;
	bool hasAura;
	f32 faceYaw;
	bool hasFaceYaw;

	// -- last right click that landed on the ground
	bool hasPick;
	f32v3 pick;
	// actors as given, for picking, and the one the last click landed on
	std::vector<csim::ViewportActor> actorList;
	// vertices each actor is drawn with in the actors mesh
	std::vector<ImplViewportActorRange> actorRanges;
	std::optional<u32> picked;
	// a right click landed since the last take, on a person or not
	bool clicked;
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
	// the first person view is written instead of the isometric one
	bool captureFirst;
	bool captureDone;
};

// compiles a shader, after the shared cut away code when `cutaway` is set
static
auto impl_viewport_shader(
	u32 const kind,
	char const * const source,
	bool const cutaway
) -> u32
{
	u32 const shader = glCreateShader(kind);
	srat::array<char const *, 3> const sources {
		"#version 330 core\n",
		cutaway ? skImplViewportHiddenFrag : "",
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

// links a program, whose fragment shader can call the shared cut away code
//   when `cutaway` is set
static
auto impl_viewport_program(
	char const * const vert,
	char const * const frag,
	bool const cutaway
) -> u32
{
	u32 const program = glCreateProgram();
	u32 const vertShader = impl_viewport_shader(GL_VERTEX_SHADER, vert, false);
	u32 const fragShader = (
		impl_viewport_shader(GL_FRAGMENT_SHADER, frag, cutaway)
	);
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
	f32v3 const feet = (
		actor.position + f32v3 { 0.0f, skImplViewportActorLift, 0.0f }
	);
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

// thickness in meters of a vehicle cabin's walls and pillars, of its roof,
//   and of its floor, which stays under the feet of whoever stands on it
static constexpr f32 skImplViewportBodyShell = 0.06f;
static constexpr f32 skImplViewportBodyRoof = 0.12f;
static constexpr f32 skImplViewportBodyFloor = 0.008f;
// share of a cabin's height that its windows start at
static constexpr f32 skImplViewportBodySill = 0.42f;
// widest a window of a vehicle gets before a pillar splits it, in meters
static constexpr f32 skImplViewportBodyPaneMax = 1.4f;

// adds the hollow cabin of a body, in its own frame, from `back` to its front,
//   with its own back wall and rear window unless `closedBack`
static
auto impl_viewport_body_cabin(
	std::vector<ImplViewportVertex> & out,
	std::vector<ImplViewportVertex> & panes,
	csim::ViewportBody const & body,
	f32 const back,
	bool const closedBack
) -> void
{
	f32 const s = skImplViewportBodyShell;
	f32 const height = body.size.y;
	f32 const sill = height * skImplViewportBodySill;
	f32 const roof = height - skImplViewportBodyRoof;
	f32 const x0 = back;
	f32 const x1 = body.size.x * 0.5f;
	f32 const z0 = -body.size.z * 0.5f;
	f32 const z1 = body.size.z * 0.5f;
	f32v3 const color = body.color;
	f32v3 const tint = { 0.55f, 0.75f, 0.86f };
	u8 const all = csim::skViewportFacesAll;

	// -- floor, roof, and the walls below the windows
	f32 const floor = skImplViewportBodyFloor;
	impl_viewport_box(out, { x0, 0.0f, z0 }, { x1, floor, z1 }, color, all);
	impl_viewport_box(out, { x0, roof, z0 }, { x1, height, z1 }, color, all);
	impl_viewport_box(out, { x0, 0.0f, z0 }, { x1, sill, z0 + s }, color, all);
	impl_viewport_box(out, { x0, 0.0f, z1 - s }, { x1, sill, z1 }, color, all);
	impl_viewport_box(out, { x1 - s, 0.0f, z0 }, { x1, sill, z1 }, color, all);

	// -- pillars along both sides, with panes between them
	f32 const length = x1 - x0;
	u32 const count = static_cast<u32>(
		std::max(1.0f, std::ceil(length / skImplViewportBodyPaneMax))
	);
	for (u32 index = 0u; index <= count; ++index) {
		f32 const at = x0 + length * static_cast<f32>(index) / count;
		f32 const lo = std::max(x0, at - s);
		f32 const hi = std::min(x1, at + s);
		impl_viewport_box(
			out, { lo, sill, z0 }, { hi, roof, z0 + s }, color, all
		);
		impl_viewport_box(
			out, { lo, sill, z1 - s }, { hi, roof, z1 }, color, all
		);
	}
	for (u32 index = 0u; index < count; ++index) {
		f32 const lo = x0 + length * static_cast<f32>(index) / count + s;
		f32 const hi = x0 + length * static_cast<f32>(index + 1u) / count - s;
		impl_viewport_box(
			panes, { lo, sill, z0 + s * 0.25f }, { hi, roof, z0 + s * 0.75f },
			tint, all
		);
		impl_viewport_box(
			panes, { lo, sill, z1 - s * 0.75f }, { hi, roof, z1 - s * 0.25f },
			tint, all
		);
	}

	// -- the windscreen, and the rear window when nothing is behind
	impl_viewport_box(
		panes, { x1 - s * 0.75f, sill, z0 + s }, { x1 - s * 0.25f, roof, z1 - s },
		tint, all
	);
	if (!closedBack) {
		impl_viewport_box(
			out, { x0, 0.0f, z0 }, { x0 + s, sill, z1 }, color, all
		);
		impl_viewport_box(
			panes,
			{ x0 + s * 0.25f, sill, z0 + s }, { x0 + s * 0.75f, roof, z1 - s },
			tint, all
		);
	}
}

// turns vertices in a body's frame to head along its heading, from its middle
static
auto impl_viewport_body_place(
	std::vector<ImplViewportVertex> & out,
	std::vector<ImplViewportVertex> const & local,
	csim::ViewportBody const & body
) -> void
{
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

// adds a body turned around the up axis to head along its heading: a solid
//   box behind its cabin, if any, and the cabin's windows to `panes`
static
auto impl_viewport_body(
	std::vector<ImplViewportVertex> & out,
	std::vector<ImplViewportVertex> & panes,
	csim::ViewportBody const & body
) -> void
{
	std::vector<ImplViewportVertex> local;
	std::vector<ImplViewportVertex> localPanes;
	f32v3 const half = body.size * 0.5f;
	f32 const cabin = std::clamp(body.cabin, 0.0f, 1.0f);
	f32 const back = half.x - cabin * body.size.x;
	bool const solid = cabin < 1.0f;
	if (solid) {
		impl_viewport_box(
			local,
			{ -half.x, 0.0f, -half.z },
			{ back, body.size.y, half.z },
			body.color,
			csim::skViewportFacesAll
		);
	}
	if (cabin > 0.0f) {
		impl_viewport_body_cabin(local, localPanes, body, back, solid);
	}
	impl_viewport_body_place(out, local, body);
	impl_viewport_body_place(panes, localPanes, body);
}

// the target the scene is drawn into
static
auto impl_viewport_draw_fbo(
	ImplViewportTarget const & target,
	i32 const samples
) -> u32
{
	return samples > 1 ? target.msFbo : target.colorFbo;
}

// reallocates the color target when the panel changes size or the sample
//   count changes
static
auto impl_viewport_resize(
	ImplViewportTarget & target,
	i32 const samples,
	i32v2 const size
) -> void
{
	if (
		size.x == target.size.x && size.y == target.size.y
		&& target.samplesApplied == samples
	) { return; }
	target.size = size;
	target.samplesApplied = samples;
	glBindRenderbuffer(GL_RENDERBUFFER, target.msColor);
	glRenderbufferStorageMultisample(
		GL_RENDERBUFFER, samples, GL_RGBA8, size.x, size.y
	);
	glBindRenderbuffer(GL_RENDERBUFFER, target.msDepth);
	glRenderbufferStorageMultisample(
		GL_RENDERBUFFER, samples, GL_DEPTH_COMPONENT32F, size.x, size.y
	);
	glBindTexture(GL_TEXTURE_2D, target.colorTexture);
	glTexImage2D(
		GL_TEXTURE_2D, 0, GL_RGBA8, size.x, size.y, 0, GL_RGBA,
		GL_UNSIGNED_BYTE, nullptr
	);
	glBindRenderbuffer(GL_RENDERBUFFER, target.depthBuffer);
	glRenderbufferStorage(
		GL_RENDERBUFFER, GL_DEPTH_COMPONENT32F, size.x, size.y
	);
}

// makes the framebuffers of a target, sized by the panel when it is drawn
static
auto impl_viewport_target_create(
	ImplViewportTarget & target,
	i32 const samples
) -> void
{
	glGenTextures(1, &target.colorTexture);
	glBindTexture(GL_TEXTURE_2D, target.colorTexture);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	glGenRenderbuffers(1, &target.depthBuffer);
	glGenRenderbuffers(1, &target.msColor);
	glGenRenderbuffers(1, &target.msDepth);
	glGenFramebuffers(1, &target.msFbo);
	glGenFramebuffers(1, &target.colorFbo);
	impl_viewport_resize(target, samples, { 16, 16 });
	glBindFramebuffer(GL_FRAMEBUFFER, target.colorFbo);
	glFramebufferTexture2D(
		GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D,
		target.colorTexture, 0
	);
	glFramebufferRenderbuffer(
		GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER,
		target.depthBuffer
	);
	glBindFramebuffer(GL_FRAMEBUFFER, target.msFbo);
	glFramebufferRenderbuffer(
		GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, target.msColor
	);
	glFramebufferRenderbuffer(
		GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, target.msDepth
	);
}

static
auto impl_viewport_target_destroy(ImplViewportTarget & target) -> void
{
	glDeleteFramebuffers(1, &target.colorFbo);
	glDeleteTextures(1, &target.colorTexture);
	glDeleteRenderbuffers(1, &target.depthBuffer);
	glDeleteRenderbuffers(1, &target.msColor);
	glDeleteRenderbuffers(1, &target.msDepth);
	glDeleteFramebuffers(1, &target.msFbo);
}

static
auto impl_viewport_camera(
	csim::Viewport const & viewport,
	f32 const aspect
) -> ImplViewportCamera
{
	f32 const pitchCos = std::cos(viewport.pitch);
	f32v3 const forward = f32v3_normalize(
		f32v3 {
			.x = -std::sin(viewport.yaw) * pitchCos,
			.y = -std::sin(viewport.pitch),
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
	f32m44 ortho = f32m44_ortho(half, 1.0f, skImplViewportClipFar);
	if (viewport.reverseZ) {
		// depth from -1 .. 1 to 1 .. 0
		f32m44 const flip {
			1.0f, 0.0f, 0.0f, 0.0f,
			0.0f, 1.0f, 0.0f, 0.0f,
			0.0f, 0.0f, -0.5f, 0.0f,
			0.0f, 0.0f, 0.5f, 1.0f,
		};
		ortho = flip * ortho;
	}
	f32m44 const proj = ortho;
	return {
		.eye = eye,
		.forward = forward,
		.right = right,
		.up = f32v3_cross(right, forward),
		.viewProj = proj * view,
		.half = half,
		.scaleY = 1.0f / half.y,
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
	f32v3 const lamp { 0.95f, 0.9f, 0.8f };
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
		.interior = impl_viewport_mix(lamp * 0.85f, white * 0.95f, day),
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
		if (box.emit <= 0.0f) { continue; }

		// -- without a direction it shines all round, like a lamp
		bool const radial = length < 0.5f;
		f32v2 const out = (
			radial
			? f32v2 { 0.0f, 0.0f }
			: f32v2 { box.outward.x / length, box.outward.y / length }
		);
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
				if (distance >= reach) { continue; }
				if (!radial && front < 0.3f) { continue; }
				f32 const fade = 1.0f - distance / reach;
				f32 const cone = radial ? 1.0f : front / distance;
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
	ImplViewportPass const & pass,
	u32 const program
) -> void
{
	impl_viewport_uniform_f32(program, "uCutY", pass.cutY);
	impl_viewport_uniform_f32(program, "uFloorY", pass.floorY);
	impl_viewport_uniform_f32(program, "uWaist", pass.waist);
	impl_viewport_uniform_v3(program, "uForward", pass.camera.forward);
	impl_viewport_uniform_v3(program, "uPivot", pass.pivot);
}

// one sun matrix for each layer of the shadow map
struct ImplViewportCascades {
	i32 count;
	srat::array<f32m44, skImplViewportCascades> matrices;
	// how much larger a texel is than the first one, for the bias
	srat::array<f32, skImplViewportCascades> bias;
};

static
auto impl_viewport_draw_shadow(
	csim::Viewport const & viewport,
	ImplViewportPass const & pass,
	ImplViewportCascades const & cascades
) -> void
{
	glBindFramebuffer(GL_FRAMEBUFFER, viewport.shadowFbo);
	glViewport(0, 0, viewport.shadowSize, viewport.shadowSize);
	glUseProgram(viewport.depthProgram);
	glClearDepth(1.0);
	glDepthFunc(GL_LESS);
	impl_viewport_uniform_cut(pass, viewport.depthProgram);
	// what the camera cuts away is not cut from the shadows, they would move
	//   with the view
	glUniform3f(
		glGetUniformLocation(viewport.depthProgram, "uForward"), 0.0f, 0.0f,
		0.0f
	);
	for (i32 layer = 0; layer < cascades.count; layer++) {
		glFramebufferTextureLayer(
			GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, viewport.shadowTexture, 0,
			layer
		);
		glClear(GL_DEPTH_BUFFER_BIT);
		impl_viewport_uniform_m44(
			viewport.depthProgram, "uLightViewProj",
			cascades.matrices[static_cast<usize>(layer)]
		);
		impl_viewport_draw_meshes(viewport);
	}
}

static
auto impl_viewport_draw_scene(
	csim::Viewport const & viewport,
	ImplViewportTarget const & target,
	ImplViewportPass const & pass,
	ImplViewportCascades const & cascades,
	ImplViewportLight const & light
) -> void
{
	u32 const program = viewport.sceneProgram;
	f32v3 const sky = light.sky;
	glBindFramebuffer(
		GL_FRAMEBUFFER, impl_viewport_draw_fbo(target, viewport.samples)
	);
	glViewport(0, 0, target.size.x, target.size.y);
	glClearColor(sky.x, sky.y, sky.z, 1.0f);
	glClearDepth(viewport.reverseZ ? 0.0 : 1.0);
	glDepthFunc(viewport.reverseZ ? GL_GEQUAL : GL_LEQUAL);
	glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

	// -- the sky, which is not in the depth buffer
	{
		u32 const sky = viewport.skyProgram;
		ImplViewportCamera const & camera = pass.camera;
		bool const perspective = camera.half.x == 0.0f;
		f32 const tanY = 1.0f / camera.scaleY;
		f32 const aspect = (
			static_cast<f32>(target.size.x) / static_cast<f32>(target.size.y)
		);
		glUseProgram(sky);
		impl_viewport_uniform_v3(sky, "uHorizon", light.sky);
		impl_viewport_uniform_v3(
			sky, "uZenith",
			{
				light.sky.x * skImplViewportZenith.x,
				light.sky.y * skImplViewportZenith.y,
				light.sky.z * skImplViewportZenith.z,
			}
		);
		impl_viewport_uniform_v3(sky, "uForward", camera.forward);
		impl_viewport_uniform_v3(sky, "uRight", camera.right);
		impl_viewport_uniform_v3(sky, "uUp", camera.up);
		glUniform2f(glGetUniformLocation(sky, "uTan"), tanY * aspect, tanY);
		glUniform1i(
			glGetUniformLocation(sky, "uPerspective"), perspective ? 1 : 0
		);
		glDisable(GL_DEPTH_TEST);
		glBindVertexArray(viewport.skyVao);
		glDrawArrays(GL_TRIANGLES, 0, 3);
		glEnable(GL_DEPTH_TEST);
	}
	glUseProgram(program);
	impl_viewport_uniform_m44(program, "uViewProj", pass.camera.viewProj);
	glUniformMatrix4fv(
		glGetUniformLocation(program, "uLightViewProj"), cascades.count,
		GL_FALSE, cascades.matrices[0].m.ptr()
	);
	glUniform1fv(
		glGetUniformLocation(program, "uCascadeBias"), cascades.count,
		cascades.bias.ptr()
	);
	glUniform1i(glGetUniformLocation(program, "uCascades"), cascades.count);
	impl_viewport_uniform_v3(program, "uSunDir", light.sunDir);
	impl_viewport_uniform_v3(program, "uSunColor", light.sunColor);
	impl_viewport_uniform_v3(program, "uAmbient", light.ambient);
	impl_viewport_uniform_v3(program, "uInterior", light.interior);
	impl_viewport_uniform_v3(program, "uFogColor", sky);
	impl_viewport_uniform_f32(
		program, "uFogDensity", viewport.fog ? viewport.fogDensity : 0.0f
	);
	impl_viewport_uniform_f32(program, "uViewDepth", 60.0f);
	impl_viewport_uniform_cut(pass, program);
	f32v2 const hover = (
		pass.hover && viewport.hoverTile
		? f32v2 {
			static_cast<f32>(viewport.hoverTile->x),
			static_cast<f32>(viewport.hoverTile->y),
		}
		: f32v2 { -1.0e6f, -1.0e6f }
	);
	glUniform2f(glGetUniformLocation(program, "uHoverTile"), hover.x, hover.y);
	std::unordered_map<u64, u32>::const_iterator const found = (
		viewport.buildingTiles.find(
			impl_viewport_tile_key(pass.pivot.x, pass.pivot.z)
		)
	);
	impl_viewport_uniform_f32(
		program, "uBuilding",
		found == viewport.buildingTiles.end()
		? 0.0f : static_cast<f32>(found->second)
	);
	impl_viewport_uniform_f32(program, "uNight", light.night);
	impl_viewport_uniform_f32(program, "uWet", viewport.wet);
	impl_viewport_uniform_v3(program, "uEye", pass.camera.eye);
	impl_viewport_uniform_f32(
		program, "uGrainFade",
		0.0f
		// pass.cascaded
		// ? -1.0f : 1.0f - f32_clamp((viewport.zoom - 10.0f) / 20.0f, 0.0f, 1.0f)
	);
	impl_viewport_uniform_f32(program, "uDim", pass.dim);
	glUniform4f(
		glGetUniformLocation(program, "uSpillRect"),
		viewport.spillRect.x, viewport.spillRect.y,
		viewport.spillRect.z, viewport.spillRect.w
	);
	glActiveTexture(GL_TEXTURE1);
	glBindTexture(GL_TEXTURE_2D, viewport.spillTexture);
	glUniform1i(glGetUniformLocation(program, "uSpill"), 1);
	glActiveTexture(GL_TEXTURE0);
	glBindTexture(GL_TEXTURE_2D_ARRAY, viewport.shadowTexture);
	glUniform1i(glGetUniformLocation(program, "uShadow"), 0);
	impl_viewport_uniform_f32(
		program, "uShadowTexel", 1.0f / static_cast<f32>(viewport.shadowSize)
	);
	impl_viewport_uniform_f32(program, "uShadowBias", viewport.shadowBias);
	static constexpr i32 skTaps[] = { 1, 8, 16 };
	i32 const taps = skTaps[viewport.shadowSoft];
	glUniform1i(glGetUniformLocation(program, "uShadowTaps"), taps);
	impl_viewport_uniform_f32(program, "uShadowRadius", viewport.shadowRadius);
	glActiveTexture(GL_TEXTURE2);
	glBindTexture(GL_TEXTURE_2D, viewport.noiseTexture);
	glUniform1i(glGetUniformLocation(program, "uNoise"), 2);
	glActiveTexture(GL_TEXTURE0);
	glUniform1i(
		glGetUniformLocation(program, "uShadowOn"), viewport.shadowOn ? 1 : 0
	);
	impl_viewport_mesh_draw(viewport.scene);
	impl_viewport_mesh_draw(viewport.bodies);

	// -- the parts of people behind something show as a flat silhouette. the
	//   people are not in the depth buffer yet, so flipping the depth test
	//   only passes where the world is in front of them
	if (pass.silhouette) {
		glUniform1i(glGetUniformLocation(program, "uSilhouette"), 1);
		glDepthFunc(viewport.reverseZ ? GL_LESS : GL_GREATER);
		glDepthMask(GL_FALSE);
		glEnable(GL_CULL_FACE);
		glCullFace(GL_BACK);
		glEnable(GL_BLEND);
		glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
		impl_viewport_mesh_draw(viewport.actors);
		glDisable(GL_BLEND);
		glDisable(GL_CULL_FACE);
		glDepthMask(GL_TRUE);
		glDepthFunc(viewport.reverseZ ? GL_GEQUAL : GL_LEQUAL);
		glUniform1i(glGetUniformLocation(program, "uSilhouette"), 0);
	}

	// -- the person looking is not drawn, their head would fill the view
	glUniform4f(
		glGetUniformLocation(program, "uAura"),
		viewport.aura.x, viewport.aura.y, viewport.aura.z,
		viewport.hasAura ? 1.0f : 0.0f
	);
	glUniform3f(
		glGetUniformLocation(program, "uSelf"),
		pass.selfAt.x, pass.selfAt.y, skImplViewportSelfRadius
	);
	glUniform1i(
		glGetUniformLocation(program, "uSelfHide"), pass.hasSelf ? 1 : 0
	);
	ImplViewportActorRange const * skip = nullptr;
	if (pass.hasSelf && pass.selfActor) {
		for (ImplViewportActorRange const & range : viewport.actorRanges) {
			if (range.id == *pass.selfActor) { skip = &range; }
		}
	}
	if (skip != nullptr) {
		// left out entirely, nothing of it can poke into the view
		glUniform1i(glGetUniformLocation(program, "uSelfHide"), 0);
		glBindVertexArray(viewport.actors.vao);
		glDrawArrays(GL_TRIANGLES, 0, skip->first);
		glDrawArrays(
			GL_TRIANGLES, skip->first + skip->count,
			viewport.actors.vertexCount - skip->first - skip->count
		);
	}
	else {
		impl_viewport_mesh_draw(viewport.actors);
	}

	// -- outlines, hulls a little larger than the people that only show the
	//   back faces around them
	glUniform1i(glGetUniformLocation(program, "uGlass"), 3);
	glUniform1i(
		glGetUniformLocation(program, "uSelfHide"), pass.hasSelf ? 1 : 0
	);
	glEnable(GL_CULL_FACE);
	glCullFace(GL_FRONT);
	impl_viewport_mesh_draw(viewport.outlineMesh);
	glDisable(GL_CULL_FACE);
	glUniform1i(glGetUniformLocation(program, "uSelfHide"), 0);
	glUniform1i(glGetUniformLocation(program, "uGlass"), 0);

	// -- footprints and the panes of windows over everything solid, which
	//   shows through
	bool const blended = (
		viewport.glass.vertexCount > 0
		|| viewport.bodyGlass.vertexCount > 0
		|| viewport.printMesh.vertexCount > 0
	);
	if (blended) {
		glDepthMask(GL_FALSE);
		glEnable(GL_BLEND);
		glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
		glUniform1i(glGetUniformLocation(program, "uGlass"), 2);
		impl_viewport_mesh_draw(viewport.printMesh);
		glUniform1i(glGetUniformLocation(program, "uGlass"), 1);
		impl_viewport_uniform_f32(
			program, "uGlassAlpha", skImplViewportGlassAlpha
		);
		impl_viewport_mesh_draw(viewport.glass);
		impl_viewport_mesh_draw(viewport.bodyGlass);
		glDisable(GL_BLEND);
		glDepthMask(GL_TRUE);
		glUniform1i(glGetUniformLocation(program, "uGlass"), 0);
	}
}

// writes the color target to the requested file as a binary ppm
static
auto impl_viewport_capture(csim::Viewport & viewport) -> void
{
	ImplViewportTarget const & target = (
		viewport.captureFirst ? viewport.first : viewport.iso
	);
	i32v2 const size = target.size;
	std::vector<u8> pixels(static_cast<usize>(size.x * size.y) * 4u);
	glBindFramebuffer(GL_FRAMEBUFFER, target.colorFbo);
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
	ImplViewportTarget const & target,
	ImplViewportPass const & pass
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
	ImplViewportCascades cascades {};
	cascades.count = pass.cascaded ? skImplViewportCascades : 1;
	for (i32 c = 0; c < cascades.count; c++) {
		usize const at = static_cast<usize>(c);
		f32 const reach = (
			pass.cascaded ? skImplViewportCascadeReach[at] : pass.shadowReach
		);
		// centered on the eyes so turning does not change which cascade
		//   holds a point, and moved in whole texels so edges do not crawl
		f32v3 center = pass.cascaded ? pass.camera.eye : pass.shadowCenter;
		f32v3 const axisX = f32v3_normalize(
			f32v3_cross({ 0.0f, 1.0f, 0.0f }, light.sunDir)
		);
		f32v3 const axisY = f32v3_cross(light.sunDir, axisX);
		f32 const texel = (
			2.0f * reach / static_cast<f32>(viewport.shadowSize)
		);
		f32 const gx = f32v3_dot(center, axisX);
		f32 const gy = f32v3_dot(center, axisY);
		center = (
			center
			+ axisX * (std::round(gx / texel) * texel - gx)
			+ axisY * (std::round(gy / texel) * texel - gy)
		);
		f32v3 const lightEye = (
			center + light.sunDir * skImplViewportSunDistance
		);
		f32m44 const lightView = (
			f32m44_lookat(lightEye, center, { 0.0f, 1.0f, 0.0f })
		);
		cascades.matrices[at] = (
			f32m44_ortho({ reach, reach }, 1.0f, skImplViewportSunClipFar)
			* lightView
		);
		cascades.bias[at] = (
			pass.cascaded ? reach / skImplViewportCascadeReach[0] : 1.0f
		);
	}
	if (viewport.reverseZ) {
		viewport.clipControl(
			skImplViewportLowerLeft, skImplViewportMinusOneToOne
		);
	}
	if (viewport.shadowOn) {
		impl_viewport_draw_shadow(viewport, pass, cascades);
	}
	if (viewport.reverseZ) {
		viewport.clipControl(
			skImplViewportLowerLeft, skImplViewportZeroToOne
		);
	}
	impl_viewport_draw_scene(viewport, target, pass, cascades, light);
	if (viewport.reverseZ) {
		viewport.clipControl(
			skImplViewportLowerLeft, skImplViewportMinusOneToOne
		);
	}
	if (viewport.samples > 1) {
		glBindFramebuffer(GL_READ_FRAMEBUFFER, target.msFbo);
		glBindFramebuffer(GL_DRAW_FRAMEBUFFER, target.colorFbo);
		glBlitFramebuffer(
			0, 0, target.size.x, target.size.y,
			0, 0, target.size.x, target.size.y,
			GL_COLOR_BUFFER_BIT, GL_NEAREST
		);
	}
	bool const captured = (
		&target == (viewport.captureFirst ? &viewport.first : &viewport.iso)
	);
	if (captured && !viewport.capturePath.empty()) {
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

// draws the minimap in the corner, a square window around the camera turned
//   so that up on it is the way the camera looks, with the people and the view
//   on it, and moves the camera to where it is clicked or dragged
static
auto impl_viewport_minimap_draw(
	csim::Viewport & viewport,
	ImplViewportCamera const & camera,
	ImVec2 const origin,
	ImVec2 const size,
	bool const first
) -> void
{
	i32v2 const tiles = viewport.minimapTiles;
	if (tiles.x <= 0 || tiles.y <= 0) { return; }
	f32 const frame = skImplViewportMinimapSize;
	f32 const scale = frame / skImplViewportMinimapSpan;
	f32 const tile = skImplViewportTileSize;
	ImVec2 const min {
		origin.x + size.x - frame - 8.0f, origin.y + size.y - frame - 8.0f
	};
	ImVec2 const middle { min.x + frame * 0.5f, min.y + frame * 0.5f };

	// -- screen right and up as directions on the ground
	//   and the first person view is centered on the one looking
	f32 const forwardLength = std::max(
		std::hypot(camera.forward.x, camera.forward.z), 1e-4f
	);
	f32v2 const up {
		camera.forward.x / forwardLength, camera.forward.z / forwardLength
	};
	f32v2 const right { -up.y, up.x };
	f32v2 const center = (
		first
		? f32v2 { camera.eye.x, camera.eye.z }
		: f32v2 { viewport.target.x, viewport.target.z }
	);
	auto const toMap = [&](f32 const x, f32 const z) -> ImVec2 {
		f32 const dx = (x - center.x) / tile * scale;
		f32 const dz = (z - center.y) / tile * scale;
		return ImVec2(
			middle.x + dx * right.x + dz * right.y,
			middle.y - (dx * up.x + dz * up.y)
		);
	};
	ImDrawList * const drawList = ImGui::GetWindowDrawList();
	drawList->PushClipRect(min, min + ImVec2(frame, frame), true);
	drawList->AddRectFilled(
		min, min + ImVec2(frame, frame), IM_COL32(0, 0, 0, 150)
	);

	// -- the baked image as a turned quad
	f32 const x0 = static_cast<f32>(viewport.minimapOrigin.x) * tile;
	f32 const z0 = static_cast<f32>(viewport.minimapOrigin.y) * tile;
	f32 const x1 = x0 + static_cast<f32>(tiles.x) * tile;
	f32 const z1 = z0 + static_cast<f32>(tiles.y) * tile;
	drawList->AddImageQuad(
		static_cast<ImTextureID>(viewport.minimapTexture),
		toMap(x0, z0), toMap(x1, z0), toMap(x1, z1), toMap(x0, z1),
		ImVec2(0.0f, 0.0f), ImVec2(1.0f, 0.0f),
		ImVec2(1.0f, 1.0f), ImVec2(0.0f, 1.0f)
	);

	// -- clicking or dragging puts the camera where the mouse is
	ImGui::SetCursorScreenPos(min);
	ImGui::InvisibleButton("minimap", ImVec2(frame, frame));
	if (
		!first && ImGui::IsItemActive()
		&& ImGui::IsMouseDown(ImGuiMouseButton_Left)
	) {
		ImVec2 const mouse = ImGui::GetIO().MousePos;
		f32 const sx = (mouse.x - middle.x) / scale * tile;
		f32 const sy = (middle.y - mouse.y) / scale * tile;
		viewport.target.x += sx * right.x + sy * up.x;
		viewport.target.z += sx * right.y + sy * up.y;
	}

	// -- people and what the camera sees, which stays upright
	f32 const cut = (
		first
		? static_cast<f32>(viewport.view.level + 1) * viewport.levelHeight
			- skImplViewportSlabCut
		: impl_viewport_cut(viewport)
	);
	for (csim::ViewportActor const & actor : viewport.actorList) {
		if (actor.position.y > cut) { continue; }
		if (first && actor.id == viewport.view.actor) { continue; }
		drawList->AddCircleFilled(
			toMap(actor.position.x, actor.position.z), 2.0f,
			IM_COL32(255, 255, 255, 255)
		);
	}
	if (first) {
		// the wedge the eye sees, and the one looking in the middle
		f32 const fovY = viewport.fov * (std::numbers::pi_v<f32> / 180.0f);
		f32 const aspect = size.x / size.y;
		f32 const half = std::atan(std::tan(fovY * 0.5f) * aspect);
		f32 const length = frame * 0.45f;
		for (f32 const side : { -1.0f, 1.0f }) {
			f32 const angle = half * side;
			drawList->AddLine(
				middle,
				ImVec2(
					middle.x + std::sin(angle) * length,
					middle.y - std::cos(angle) * length
				),
				IM_COL32(255, 220, 80, 200)
			);
		}
		drawList->AddCircleFilled(middle, 3.5f, IM_COL32(255, 220, 80, 255));
		drawList->PopClipRect();
		return;
	}
	f32 const reachX = camera.half.x / tile * scale;
	f32 const reachY = (
		camera.half.y / std::sin(viewport.pitch) / tile * scale
	);
	drawList->AddRect(
		ImVec2(middle.x - reachX, middle.y - reachY),
		ImVec2(middle.x + reachX, middle.y + reachY),
		IM_COL32(255, 220, 80, 255)
	);
	drawList->PopClipRect();
}

// draws a cross over the image
static
auto impl_viewport_crosshair_at(
	ImVec2 const point,
	ImVec2 const origin,
	ImVec2 const size
) -> void
{
	ImDrawList * const drawList = ImGui::GetWindowDrawList();
	drawList->PushClipRect(origin, origin + size, true);
	f32 const arm = 8.0f;
	for (f32 const thickness : { 3.0f, 1.0f }) {
		u32 const color = (
			thickness > 1.0f
			? IM_COL32(0, 0, 0, 200) : IM_COL32(255, 255, 255, 255)
		);
		drawList->AddLine(
			ImVec2(point.x - arm, point.y), ImVec2(point.x + arm, point.y),
			color, thickness
		);
		drawList->AddLine(
			ImVec2(point.x, point.y - arm), ImVec2(point.x, point.y + arm),
			color, thickness
		);
	}
	drawList->PopClipRect();
}

// draws a cross where the pivot is, the point whose building is lit and
//   whose floor the walls are cut around
static
auto impl_viewport_crosshair_draw(
	csim::Viewport const & viewport,
	ImplViewportCamera const & camera,
	ImVec2 const origin,
	ImVec2 const size
) -> void
{
	f32v3 const at = viewport.target;
	srat::array<f32, 16> const & m = camera.viewProj.m;
	f32 const x = m[0] * at.x + m[4] * at.y + m[8] * at.z + m[12];
	f32 const y = m[1] * at.x + m[5] * at.y + m[9] * at.z + m[13];
	ImVec2 const point {
		origin.x + (x * 0.5f + 0.5f) * size.x,
		origin.y + (1.0f - (y * 0.5f + 0.5f)) * size.y,
	};
	impl_viewport_crosshair_at(point, origin, size);
}

// draws the labels of the floors that are shown over the image
static
auto impl_viewport_labels_draw(
	csim::Viewport const & viewport,
	ImplViewportCamera const & camera,
	ImVec2 const origin,
	ImVec2 const size,
	f32 const cut,
	f32 const reach,
	std::vector<csim::ViewportLabel> const & labels
) -> void
{
	ImDrawList * const drawList = ImGui::GetWindowDrawList();
	ImFont * const font = ImGui::GetFont();
	drawList->PushClipRect(origin, origin + size, true);
	for (csim::ViewportLabel const & label : labels) {
		if (label.position.y > cut) { continue; }
		if (f32v3_length(label.position - camera.eye) > reach) { continue; }

		// -- behind the camera for a perspective view, and orthographic
		//   views have a w of 1
		f32v3 const at = label.position + f32v3 { 0.0f, label.lift, 0.0f };
		srat::array<f32, 16> const & m = camera.viewProj.m;
		f32 const w = m[3] * at.x + m[7] * at.y + m[11] * at.z + m[15];
		if (w < 0.05f) { continue; }
		f32 const x = (m[0] * at.x + m[4] * at.y + m[8] * at.z + m[12]) / w;
		f32 const y = (m[1] * at.x + m[5] * at.y + m[9] * at.z + m[13]) / w;
		ImVec2 const point {
			origin.x + (x * 0.5f + 0.5f) * size.x,
			origin.y + (1.0f - (y * 0.5f + 0.5f)) * size.y,
		};
		u32 const alpha = static_cast<u32>(label.alpha * 255.0f);

		// -- a circle for no text
		if (label.text.empty()) {
			f32 const pixels = (
				label.radius * camera.scaleY / w * size.y * 0.5f
			);
			drawList->AddCircle(
				point, pixels, IM_COL32(255, 210, 120, alpha)
			);
			continue;
		}

		// -- plain text, each line centered under the point
		if (label.below) {
			f32 lineTop = point.y;
			std::string_view rest = label.text;
			while (!rest.empty()) {
				usize const end = std::min(rest.find('\n'), rest.size());
				std::string_view const text = rest.substr(0u, end);
				rest = rest.substr(std::min(end + 1u, rest.size()));
				ImVec2 const line = font->CalcTextSizeA(
					skImplViewportTextSize,
					FLT_MAX,
					0.0f,
					text.data(),
					text.data() + text.size()
				);
				ImVec2 const top { point.x - line.x * 0.5f, lineTop };
				drawList->AddText(
					font,
					skImplViewportTextSize,
					top + ImVec2(1.0f, 1.0f),
					IM_COL32(0, 0, 0, alpha),
					text.data(),
					text.data() + text.size()
				);
				drawList->AddText(
					font,
					skImplViewportTextSize,
					top,
					IM_COL32(255, 210, 120, alpha),
					text.data(),
					text.data() + text.size()
				);
				lineTop += line.y;
			}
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
		if (label.tint != 0u) {
			drawList->AddRect(
				min, min + extent + padding * 2.0f,
				label.tint == 1u
				? IM_COL32(80, 205, 255, alpha) : IM_COL32(255, 100, 215, alpha),
				3.0f, 0, 2.0f
			);
		}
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

// writes the status line along the bottom of an image
static
auto impl_viewport_status_draw(
	csim::Viewport const & viewport,
	ImVec2 const origin,
	ImVec2 const size
) -> void
{
	if (viewport.status.empty()) { return; }
	ImDrawList * const drawList = ImGui::GetWindowDrawList();
	ImVec2 const extent = ImGui::CalcTextSize(viewport.status.c_str());
	ImVec2 const min = ImVec2(
		origin.x + (size.x - extent.x) * 0.5f,
		origin.y + size.y - extent.y - 14.0f
	);
	drawList->AddRectFilled(
		min - ImVec2(8.0f, 4.0f), min + extent + ImVec2(8.0f, 4.0f),
		IM_COL32(0, 0, 0, 170), 4.0f
	);
	drawList->AddText(
		min, IM_COL32(255, 255, 255, 235), viewport.status.c_str()
	);
	if (viewport.say.empty()) { return; }
	ImVec2 const said = ImGui::CalcTextSize(viewport.say.c_str());
	ImVec2 const top = ImVec2(
		origin.x + (size.x - said.x) * 0.5f, min.y - said.y - 14.0f
	);
	drawList->AddRectFilled(
		top - ImVec2(8.0f, 4.0f), top + said + ImVec2(8.0f, 4.0f),
		IM_COL32(0, 0, 0, 170), 4.0f
	);
	drawList->AddText(
		top, IM_COL32(255, 205, 70, 255), viewport.say.c_str()
	);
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

	// -- w and s show a floor higher or lower
	i32 const floors = (
		(ImGui::IsKeyPressed(ImGuiKey_W, false) ? 1 : 0)
		- (ImGui::IsKeyPressed(ImGuiKey_S, false) ? 1 : 0)
	);
	if (floors != 0) {
		viewport.level = impl_viewport_level_clamp(
			viewport, viewport.level + floors
		);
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
		f32 const perPixel = 2.0f * camera.half.y / size.y;
		f32v2 const ahead = {
			camera.forward.x / std::cos(viewport.pitch),
			camera.forward.z / std::cos(viewport.pitch),
		};
		f32 const aheadPerPixel = perPixel / std::sin(viewport.pitch);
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
	viewport.clicked = true;
}

// returns a square of blue noise as bytes, made with void and cluster so that
//   neighbors differ and the shadow filter's error does not clump
static
auto impl_viewport_noise_create() -> std::vector<u8>
{
	constexpr i32 side = skImplViewportNoiseSize;
	constexpr i32 total = side * side;
	constexpr i32 reach = 7;
	constexpr f32 sigma = 1.9f;

	// -- the energy a point adds to the points around it, wrapping
	std::vector<f32> kernel;
	for (i32 y = -reach; y <= reach; ++y) {
		for (i32 x = -reach; x <= reach; ++x) {
			f32 const distance2 = static_cast<f32>(x * x + y * y);
			kernel.push_back(std::exp(-distance2 / (2.0f * sigma * sigma)));
		}
	}
	std::vector<f32> energy(static_cast<usize>(total), 0.0f);
	std::vector<u8> bits(static_cast<usize>(total), 0u);
	auto const splat = [&](i32 const at, f32 const sign) -> void {
		i32 const cx = at % side;
		i32 const cy = at / side;
		usize next = 0u;
		for (i32 y = -reach; y <= reach; ++y) {
			for (i32 x = -reach; x <= reach; ++x) {
				i32 const px = (cx + x + side) % side;
				i32 const py = (cy + y + side) % side;
				energy[static_cast<usize>(py * side + px)] += (
					sign * kernel[next++]
				);
			}
		}
	};
	auto const extreme = [&](u8 const wanted, bool const highest) -> i32 {
		i32 best = -1;
		for (i32 at = 0; at < total; ++at) {
			if (bits[static_cast<usize>(at)] != wanted) { continue; }
			if (best < 0) { best = at; continue; }
			f32 const value = energy[static_cast<usize>(at)];
			f32 const other = energy[static_cast<usize>(best)];
			if (highest ? value > other : value < other) { best = at; }
		}
		return best;
	};

	// -- a sparse random start, relaxed until no point wants to move
	u32 state = 0x9e3779b9u;
	i32 ones = 0;
	for (i32 at = 0; at < total; ++at) {
		state = state * 1664525u + 1013904223u;
		if ((state >> 16) % 10u == 0u) {
			bits[static_cast<usize>(at)] = 1u;
			splat(at, 1.0f);
			ones += 1;
		}
	}
	for (i32 step = 0; step < total; ++step) {
		i32 const cluster = extreme(1u, true);
		bits[static_cast<usize>(cluster)] = 0u;
		splat(cluster, -1.0f);
		i32 const hole = extreme(0u, false);
		bits[static_cast<usize>(hole)] = 1u;
		splat(hole, 1.0f);
		if (hole == cluster) { break; }
	}

	// -- ranks, taking points away from the tightest cluster, then adding
	//    them to the largest void
	std::vector<i32> rank(static_cast<usize>(total), 0);
	std::vector<u8> const start = bits;
	std::vector<f32> const startEnergy = energy;
	for (i32 at = ones - 1; at >= 0; --at) {
		i32 const cluster = extreme(1u, true);
		bits[static_cast<usize>(cluster)] = 0u;
		splat(cluster, -1.0f);
		rank[static_cast<usize>(cluster)] = at;
	}
	bits = start;
	energy = startEnergy;
	for (i32 at = ones; at < total; ++at) {
		i32 const hole = extreme(0u, false);
		bits[static_cast<usize>(hole)] = 1u;
		splat(hole, 1.0f);
		rank[static_cast<usize>(hole)] = at;
	}
	std::vector<u8> noise(static_cast<usize>(total));
	for (i32 at = 0; at < total; ++at) {
		noise[static_cast<usize>(at)] = static_cast<u8>(
			rank[static_cast<usize>(at)] * 255 / (total - 1)
		);
	}
	return noise;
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
	viewport->clipControl = reinterpret_cast<ImplViewportClipControl>(
		loader("glClipControl")
	);
	i32 extensions = 0;
	glGetIntegerv(GL_NUM_EXTENSIONS, &extensions);
	for (i32 at = 0; at < extensions; ++at) {
		char const * const name = reinterpret_cast<char const *>(
			glGetStringi(GL_EXTENSIONS, static_cast<u32>(at))
		);
		if (std::string_view(name) == "GL_ARB_clip_control") {
			viewport->reverseZ = viewport->clipControl != nullptr;
		}
	}
	viewport->levelHeight = 1.0f;
	viewport->yaw = 0.7853982f;
	viewport->pitch = skImplViewportPitch;
	viewport->zoom = 8.0f;
	viewport->fov = 80.0f;
	viewport->thirdHeight = 3.0f;
	viewport->thirdDistance = 4.0f;
	viewport->dayFraction = 0.5f;
	viewport->fogDensity = 0.004f;
	viewport->fog = true;
	glGetIntegerv(GL_MAX_SAMPLES, &viewport->samplesMax);
	viewport->samples = std::min(4, viewport->samplesMax);
	viewport->sceneProgram = impl_viewport_program(
		skImplViewportSceneVert, skImplViewportSceneFrag, true
	);
	viewport->depthProgram = impl_viewport_program(
		skImplViewportDepthVert, skImplViewportDepthFrag, true
	);
	viewport->skyProgram = impl_viewport_program(
		skImplViewportSkyVert, skImplViewportSkyFrag, false
	);
	glGenVertexArrays(1, &viewport->skyVao);

	// -- meshes, filled by the scene and the actors
	viewport->scene = impl_viewport_mesh_create();
	viewport->actors = impl_viewport_mesh_create();
	viewport->bodies = impl_viewport_mesh_create();
	viewport->glass = impl_viewport_mesh_create();
	viewport->bodyGlass = impl_viewport_mesh_create();
	viewport->printMesh = impl_viewport_mesh_create();
	viewport->outlineMesh = impl_viewport_mesh_create();
	viewport->wet = skImplViewportWetDefault;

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
	viewport->shadowSize = skImplViewportShadowSize;
	viewport->shadowOn = true;
	viewport->shadowSoft = 1;
	viewport->shadowRadius = 1.5f;
	{
		std::vector<u8> const noise = impl_viewport_noise_create();
		glGenTextures(1, &viewport->noiseTexture);
		glBindTexture(GL_TEXTURE_2D, viewport->noiseTexture);
		glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
		glTexImage2D(
			GL_TEXTURE_2D, 0, GL_R8, skImplViewportNoiseSize,
			skImplViewportNoiseSize, 0, GL_RED, GL_UNSIGNED_BYTE, noise.data()
		);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
	}
	viewport->shadowBias = skImplViewportShadowBias;
	glGenTextures(1, &viewport->shadowTexture);
	glBindTexture(GL_TEXTURE_2D_ARRAY, viewport->shadowTexture);
	glTexImage3D(
		GL_TEXTURE_2D_ARRAY, 0, GL_DEPTH_COMPONENT24, viewport->shadowSize,
		viewport->shadowSize, skImplViewportCascades, 0, GL_DEPTH_COMPONENT,
		GL_FLOAT, nullptr
	);
	glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	glTexParameteri(
		GL_TEXTURE_2D_ARRAY, GL_TEXTURE_COMPARE_MODE,
		GL_COMPARE_REF_TO_TEXTURE
	);
	glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_COMPARE_FUNC, GL_LEQUAL);
	glGenFramebuffers(1, &viewport->shadowFbo);
	glBindFramebuffer(GL_FRAMEBUFFER, viewport->shadowFbo);
	glFramebufferTextureLayer(
		GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, viewport->shadowTexture, 0, 0
	);
	glDrawBuffer(GL_NONE);
	glReadBuffer(GL_NONE);

	// -- color targets, sized by the panels
	impl_viewport_target_create(viewport->iso, viewport->samples);
	impl_viewport_target_create(viewport->first, viewport->samples);
	glBindFramebuffer(GL_FRAMEBUFFER, 0);
	return viewport;
}

auto csim::viewport_destroy(Viewport * const viewport) -> void
{
	if (viewport == nullptr) { return; }
	glDeleteProgram(viewport->sceneProgram);
	glDeleteProgram(viewport->depthProgram);
	glDeleteProgram(viewport->skyProgram);
	glDeleteVertexArrays(1, &viewport->skyVao);
	impl_viewport_mesh_destroy(viewport->scene);
	impl_viewport_mesh_destroy(viewport->actors);
	impl_viewport_mesh_destroy(viewport->bodies);
	impl_viewport_mesh_destroy(viewport->glass);
	impl_viewport_mesh_destroy(viewport->bodyGlass);
	impl_viewport_mesh_destroy(viewport->printMesh);
	impl_viewport_mesh_destroy(viewport->outlineMesh);
	glDeleteFramebuffers(1, &viewport->shadowFbo);
	impl_viewport_target_destroy(viewport->iso);
	impl_viewport_target_destroy(viewport->first);
	glDeleteTextures(1, &viewport->minimapTexture);
	glDeleteTextures(1, &viewport->spillTexture);
	glDeleteTextures(1, &viewport->noiseTexture);
	glDeleteTextures(1, &viewport->shadowTexture);
	delete viewport;
}

auto csim::viewport_samples_set(Viewport & viewport, i32 const samples) -> void
{
	viewport.samples = std::clamp(samples, 1, std::max(1, viewport.samplesMax));
}

auto csim::viewport_shadow_set(
	Viewport & viewport,
	ViewportShadow const & shadow
) -> void
{
	viewport.shadowOn = shadow.enabled;
	viewport.shadowSoft = std::clamp(shadow.soft, 0, 2);
	viewport.shadowRadius = shadow.radius;
	viewport.shadowBias = shadow.bias;
	i32 const size = std::clamp(
		shadow.size, skImplViewportShadowSizeMin, skImplViewportShadowSizeMax
	);
	if (size == viewport.shadowSize) { return; }
	viewport.shadowSize = size;
	glBindTexture(GL_TEXTURE_2D_ARRAY, viewport.shadowTexture);
	glTexImage3D(
		GL_TEXTURE_2D_ARRAY, 0, GL_DEPTH_COMPONENT24, size, size,
		skImplViewportCascades, 0, GL_DEPTH_COMPONENT, GL_FLOAT, nullptr
	);
}

auto csim::viewport_wet_set(Viewport & viewport, f32 const wet) -> void
{
	viewport.wet = std::clamp(wet, 0.0f, 1.0f);
}

auto csim::viewport_wet(Viewport const & viewport) -> f32
{
	return viewport.wet;
}

auto csim::viewport_shadow(Viewport const & viewport) -> ViewportShadow
{
	return {
		.enabled = viewport.shadowOn,
		.size = viewport.shadowSize,
		.soft = viewport.shadowSoft,
		.radius = viewport.shadowRadius,
		.bias = viewport.shadowBias,
	};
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
	std::vector<ImplViewportVertex> panes;
	f32v3 lo { FLT_MAX, FLT_MAX, FLT_MAX };
	f32v3 hi { -FLT_MAX, -FLT_MAX, -FLT_MAX };
	for (usize index = 0u; index < boxes.size(); ++index) {
		ViewportBox const & box = boxes[index];
		impl_viewport_box(
			box.glass ? panes : vertices, box.min, box.max, box.color,
			box.faces,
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
	impl_viewport_mesh_set(viewport.glass, panes);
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

// seconds since the first call, the age footprints fade with
static
auto impl_viewport_clock() -> f32
{
	static std::chrono::steady_clock::time_point const start = (
		std::chrono::steady_clock::now()
	);
	std::chrono::duration<f32> const elapsed = (
		std::chrono::steady_clock::now() - start
	);
	return elapsed.count();
}

// a hull around each person, green for the selected one, yellow for the one
//   under the cursor
static
auto impl_viewport_outlines_set(
	csim::Viewport & viewport,
	srat::slice<csim::ViewportActor const> const actors
) -> void
{
	std::vector<ImplViewportVertex> vertices;
	f32 const grow = skImplViewportOutline;
	f32 const half = skImplViewportActorWidth * 0.5f + grow;
	f32 const headHalf = skImplViewportActorHead * 0.5f + grow;
	for (csim::ViewportActor const & actor : actors) {
		f32v3 color = { 0.04f, 0.04f, 0.05f };
		auto const tinted = viewport.highlights.find(actor.id);
		if (tinted != viewport.highlights.end()) {
			color = (
				tinted->second == 1u
				? f32v3 { 0.3f, 0.8f, 1.0f } : f32v3 { 1.0f, 0.4f, 0.85f }
			);
		}
		if (viewport.hoverActor && *viewport.hoverActor == actor.id) {
			color = { 1.0f, 0.85f, 0.2f };
		}
		if (
			viewport.hasAura
			&& std::abs(viewport.aura.x - actor.position.x) < 0.3f
			&& std::abs(viewport.aura.z - actor.position.z) < 0.3f
		) {
			color = { 0.25f, 0.95f, 0.4f };
		}
		f32v3 const feet = (
			actor.position + f32v3 { 0.0f, skImplViewportActorLift, 0.0f }
		);
		f32 const body = skImplViewportActorBody;
		f32 const head = skImplViewportActorHead;
		impl_viewport_box(
			vertices,
			{ feet.x - half, feet.y + 0.02f, feet.z - half },
			{ feet.x + half, feet.y + body + grow, feet.z + half },
			color, csim::skViewportFacesAll
		);
		impl_viewport_box(
			vertices,
			{ feet.x - headHalf, feet.y + body - grow, feet.z - headHalf },
			{
				feet.x + headHalf, feet.y + body + head + grow,
				feet.z + headHalf
			},
			color, csim::skViewportFacesAll
		);
	}
	impl_viewport_mesh_set(viewport.outlineMesh, vertices);
}

// leaves a footprint every stride of walking, a foot to each side in turn,
//   and builds the mesh of those that are left
static
auto impl_viewport_prints_set(
	csim::Viewport & viewport,
	srat::slice<csim::ViewportActor const> const actors
) -> void
{
	f32 const now = impl_viewport_clock();
	for (csim::ViewportActor const & actor : actors) {
		auto const found = viewport.strides.find(actor.id);
		if (found == viewport.strides.end()) {
			viewport.strides[actor.id] = { actor.position, false };
			continue;
		}
		ImplViewportStride & stride = found->second;
		f32v2 const moved = {
			actor.position.x - stride.last.x, actor.position.z - stride.last.z
		};
		f32 const distance = std::hypot(moved.x, moved.y);
		if (distance >= 3.0f) {
			stride.last = actor.position;
			continue;
		}
		if (distance < skImplViewportStride) { continue; }
		f32v2 const direction = moved / distance;
		f32 const side = stride.right ? 1.0f : -1.0f;
		f32v3 const at = {
			actor.position.x - direction.y * 0.1f * side,
			actor.position.y,
			actor.position.z + direction.x * 0.1f * side,
		};
		viewport.prints.push_back({ at, direction, now });
		stride.last = actor.position;
		stride.right = !stride.right;
	}
	std::erase_if(
		viewport.prints,
		[now](ImplViewportPrint const & print) {
			return now - print.born > skImplViewportPrintLife;
		}
	);
	if (viewport.prints.size() > skImplViewportPrintMax) {
		viewport.prints.erase(
			viewport.prints.begin(),
			viewport.prints.begin() + static_cast<std::ptrdiff_t>(
				viewport.prints.size() - skImplViewportPrintMax
			)
		);
	}

	std::vector<ImplViewportVertex> vertices;
	f32v3 const color = { 0.1f, 0.08f, 0.07f };
	f32v3 const up = { 0.0f, 1.0f, 0.0f };
	for (ImplViewportPrint const & print : viewport.prints) {
		f32 const alpha = 1.0f - (now - print.born) / skImplViewportPrintLife;
		f32v2 const ahead = print.direction * 0.13f;
		f32v2 const across = (
			f32v2 { -print.direction.y, print.direction.x } * 0.05f
		);
		f32 const y = print.at.y + 0.02f;
		auto corner = [&](f32 const a, f32 const b) -> ImplViewportVertex {
			return {
				{
					print.at.x + ahead.x * a + across.x * b, y,
					print.at.z + ahead.y * a + across.y * b
				},
				up, color, {}, alpha, 0.0f
			};
		};
		ImplViewportVertex const c0 = corner(-1.0f, -1.0f);
		ImplViewportVertex const c1 = corner(1.0f, -1.0f);
		ImplViewportVertex const c2 = corner(1.0f, 1.0f);
		ImplViewportVertex const c3 = corner(-1.0f, 1.0f);
		for (ImplViewportVertex const & v : { c0, c1, c2, c0, c2, c3 }) {
			vertices.push_back(v);
		}
		for (ImplViewportVertex const & v : { c0, c2, c1, c0, c3, c2 }) {
			vertices.push_back(v);
		}
	}
	impl_viewport_mesh_set(viewport.printMesh, vertices);
}

auto csim::viewport_actors_set(
	Viewport & viewport,
	srat::slice<ViewportActor const> const actors
) -> void
{
	std::vector<ImplViewportVertex> vertices;
	viewport.actorRanges.clear();
	for (usize index = 0u; index < actors.size(); ++index) {
		usize const first = vertices.size();
		impl_viewport_actor(
			vertices, actors[index],
			viewport.hoverActor && *viewport.hoverActor == actors[index].id
		);
		viewport.actorRanges.push_back({
			actors[index].id, static_cast<i32>(first),
			static_cast<i32>(vertices.size() - first)
		});
	}
	impl_viewport_mesh_set(viewport.actors, vertices);
	viewport.actorList.assign(actors.begin(), actors.end());
	impl_viewport_outlines_set(viewport, actors);
	impl_viewport_prints_set(viewport, actors);
}

auto csim::viewport_bodies_set(
	Viewport & viewport,
	srat::slice<ViewportBody const> const bodies
) -> void
{
	std::vector<ImplViewportVertex> vertices;
	std::vector<ImplViewportVertex> panes;
	for (usize index = 0u; index < bodies.size(); ++index) {
		impl_viewport_body(vertices, panes, bodies[index]);
	}
	impl_viewport_mesh_set(viewport.bodies, vertices);
	impl_viewport_mesh_set(viewport.bodyGlass, panes);
}

auto csim::viewport_labels_first_set(
	Viewport & viewport,
	srat::slice<ViewportLabel const> const labels
) -> void
{
	viewport.labelsFirst.assign(labels.begin(), labels.end());
}

auto csim::viewport_highlights_set(
	Viewport & viewport,
	srat::slice<ViewportHighlight const> const highlights
) -> void
{
	viewport.highlights.clear();
	for (ViewportHighlight const & highlight : highlights) {
		viewport.highlights[highlight.actor] = highlight.tint;
	}
}

auto csim::viewport_status_set(
	Viewport & viewport,
	std::string const & status,
	std::string const & say
) -> void
{
	viewport.status = status;
	viewport.say = say;
}

auto csim::viewport_first_active(Viewport const & viewport) -> bool
{
	return viewport.firstActive;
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

auto csim::viewport_clicked_take(Viewport & viewport) -> bool
{
	bool const clicked = viewport.clicked;
	viewport.clicked = false;
	return clicked;
}

auto csim::viewport_picked_take(Viewport & viewport) -> std::optional<u32>
{
	std::optional<u32> const picked = viewport.picked;
	viewport.picked.reset();
	return picked;
}

auto csim::viewport_capture_request(
	Viewport & viewport,
	std::string const & path,
	bool const firstPerson
) -> void
{
	viewport.capturePath = path;
	viewport.captureFirst = firstPerson;
	viewport.captureDone = false;
}

auto csim::viewport_capture_done(Viewport const & viewport) -> bool
{
	return viewport.captureDone;
}

auto csim::viewport_selected_set(
	Viewport & viewport,
	std::optional<f32v3> const feet
) -> void
{
	viewport.hasAura = feet.has_value();
	if (feet) { viewport.aura = *feet; }
}

auto csim::viewport_target(Viewport const & viewport) -> f32v3
{
	return viewport.target;
}

auto csim::viewport_target_set(Viewport & viewport, f32v3 const target) -> void
{
	viewport.target = target;
}

auto csim::viewport_level(Viewport const & viewport) -> i32
{
	return viewport.level;
}

// how the isometric view is drawn, cut away around the shown floor
static
auto impl_viewport_pass_iso(
	csim::Viewport const & viewport,
	ImplViewportCamera const & camera
) -> ImplViewportPass
{
	return ImplViewportPass {
		.camera = camera,
		.cutY = impl_viewport_cut(viewport),
		.floorY = static_cast<f32>(viewport.level) * viewport.levelHeight,
		.waist = skImplViewportWaist,
		.pivot = viewport.target,
		.shadowCenter = viewport.target,
		.shadowReach = std::hypot(
			camera.half.x, camera.half.y / std::sin(viewport.pitch)
		),
		.cascaded = false,
		.dim = skImplViewportDim,
		.silhouette = true,
		.hover = true,
		.hasSelf = false,
		.selfActor = std::nullopt,
		.selfAt = {},
	};
}

// returns an opengl perspective projection, y is not flipped unlike the one of
//   the math library
static
auto impl_viewport_perspective(
	f32 const fovY,
	f32 const aspect,
	f32 const nearPlane,
	f32 const farPlane,
	bool const reversed
) -> f32m44
{
	f32 const f = 1.0f / std::tan(fovY * 0.5f);
	f32 const d = farPlane - nearPlane;
	// with a depth of 0 to 1 the near plane is 1 and the far one 0, where
	//   floating point depth has the most precision far away
	if (reversed) {
		return f32m44 {
			f / aspect, 0.0f, 0.0f, 0.0f,
			0.0f, f, 0.0f, 0.0f,
			0.0f, 0.0f, nearPlane / d, -1.0f,
			0.0f, 0.0f, nearPlane * farPlane / d, 0.0f,
		};
	}
	return f32m44 {
		f / aspect, 0.0f, 0.0f, 0.0f,
		0.0f, f, 0.0f, 0.0f,
		0.0f, 0.0f, -(farPlane + nearPlane) / d, -1.0f,
		0.0f, 0.0f, -(2.0f * farPlane * nearPlane) / d, 0.0f,
	};
}

// returns the camera and how to draw for what the first person view is of,
//   from the eyes of the person or from behind them
static
auto impl_viewport_pass_first(
	csim::Viewport & viewport,
	f32 const aspect
) -> ImplViewportPass
{
	csim::ViewportView const & view = viewport.view;
	bool const fixed = view.kind == csim::ViewportViewKind::Camera;
	// a camera is only ever looked through, never from behind
	bool const third = viewport.thirdPerson && !fixed;

	// -- where the head points
	f32v2 const facing = view.facing;
	if (std::hypot(facing.x, facing.y) > 1.0e-4f) {
		f32 const target = std::atan2(facing.x, facing.y);

		// -- turns the short way round, easing in so it does not snap
		f32 const full = 2.0f * std::numbers::pi_v<f32>;
		f32 const rate = ImGui::GetIO().DeltaTime * skImplViewportTurnRate;
		f32 const fraction = (
			viewport.hasFaceYaw && !fixed ? 1.0f - std::exp(-rate) : 1.0f
		);
		viewport.faceYaw += std::remainder(target - viewport.faceYaw, full) * (
			fraction
		);
		viewport.hasFaceYaw = true;
	}
	f32 const yaw = viewport.faceYaw + viewport.lookYaw;
	f32 const pitch = viewport.lookPitch - (fixed ? view.tilt : 0.0f);
	f32v3 const look = {
		std::sin(yaw) * std::cos(pitch),
		std::sin(pitch),
		std::cos(yaw) * std::cos(pitch),
	};
	f32 const height = fixed ? view.height : skImplViewportEyeHeight;
	f32v3 const head = view.position + f32v3 { 0.0f, height, 0.0f };

	// -- eyes, or behind and above
	f32v3 eye = head;
	f32v3 forward = look;
	if (third) {
		f32v3 const back = { std::sin(yaw), 0.0f, std::cos(yaw) };
		eye = {
			head.x - back.x * viewport.thirdDistance,
			view.position.y + viewport.thirdHeight,
			head.z - back.z * viewport.thirdDistance,
		};
		forward = f32v3_normalize(head - eye);
	}
	f32v3 const up { 0.0f, 1.0f, 0.0f };
	f32v3 const right = f32v3_normalize(f32v3_cross(forward, up));
	f32 const fovY = (
		view.fov.value_or(viewport.fov) * (std::numbers::pi_v<f32> / 180.0f)
	);
	f32m44 const proj = impl_viewport_perspective(
		fovY, aspect, skImplViewportNear, skImplViewportClipFar,
		viewport.reverseZ
	);
	f32m44 const view44 = f32m44_lookat(eye, eye + forward, up);
	ImplViewportCamera const camera {
		.eye = eye,
		.forward = forward,
		.right = right,
		.up = f32v3_cross(right, forward),
		.viewProj = proj * view44,
		.half = {},
		.scaleY = 1.0f / std::tan(fovY * 0.5f),
	};

	// -- from the eyes nothing is cut away, from behind the floor of the
	//   person is cut around like in the isometric view
	ImplViewportPass pass {
		.camera = camera,
		.cutY = FLT_MAX,
		.floorY = view.position.y,
		.waist = FLT_MAX,
		.pivot = view.position,
		.shadowCenter = head,
		.shadowReach = skImplViewportFirstReach,
		.cascaded = true,
		.dim = 1.0f,
		.silhouette = false,
		.hover = false,
		.hasSelf = !third && !fixed,
		.selfActor = view.actor,
		.selfAt = { view.position.x, view.position.z },
	};
	if (third) {
		f32 const above = static_cast<f32>(view.level + 1);
		pass.cutY = above * viewport.levelHeight - skImplViewportSlabCut;
		pass.floorY = static_cast<f32>(view.level) * viewport.levelHeight;
		pass.waist = skImplViewportWaist;
		pass.dim = skImplViewportDim;
	}
	return pass;
}

// the controls laid over the first person view
static
auto impl_viewport_first_controls(
	csim::Viewport & viewport,
	ImVec2 const origin
) -> void
{
	ImGui::SetCursorScreenPos(ImVec2(origin.x + 8.0f, origin.y + 8.0f));
	ImGui::SetNextItemWidth(140.0f);
	ImGui::SliderFloat(
		"fov", &viewport.fov, skImplViewportFovMin, skImplViewportFovMax,
		"%.0f deg"
	);
	ImGui::SetCursorScreenPos(ImVec2(origin.x + 8.0f, origin.y + 32.0f));
	ImGui::Checkbox("third person", &viewport.thirdPerson);
	f32 next = 56.0f;
	if (viewport.thirdPerson) {
		ImGui::SetCursorScreenPos(ImVec2(origin.x + 8.0f, origin.y + next));
		ImGui::SetNextItemWidth(140.0f);
		ImGui::SliderFloat(
			"height", &viewport.thirdHeight, 0.3f,
			skImplViewportThirdHeightMax, "%.1f m"
		);
		next += 24.0f;
		ImGui::SetCursorScreenPos(ImVec2(origin.x + 8.0f, origin.y + next));
		ImGui::SetNextItemWidth(140.0f);
		ImGui::SliderFloat(
			"distance", &viewport.thirdDistance, 0.5f,
			skImplViewportThirdDistanceMax, "%.1f m"
		);
		next += 24.0f;
	}
}

auto csim::viewport_panel_isometric(Viewport & viewport) -> void
{
	ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
	bool const open = ImGui::Begin("View [Isometric]");
	ImGui::PopStyleVar();
	if (!open) {
		ImGui::End();
		return;
	}
	ImVec2 const avail = ImGui::GetContentRegionAvail();
	bool const capture = (
		!viewport.capturePath.empty() && !viewport.captureFirst
	);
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
	impl_viewport_resize(viewport.iso, viewport.samples, size);
	viewport.level = impl_viewport_level_clamp(viewport, viewport.level);
	ImplViewportCamera const camera = impl_viewport_camera(
		viewport, imageSize.x / imageSize.y
	);
	impl_viewport_draw(
		viewport, viewport.iso, impl_viewport_pass_iso(viewport, camera)
	);

	ImVec2 const origin = ImGui::GetCursorScreenPos();
	ImGui::Image(
		static_cast<ImTextureID>(viewport.iso.colorTexture),
		imageSize,
		ImVec2(0.0f, 1.0f),
		ImVec2(1.0f, 0.0f)
	);
	viewport.hoverActor.reset();
	viewport.hoverTile.reset();
	if (ImGui::IsItemHovered()) {
		impl_viewport_input(viewport, camera, origin, imageSize);
	}
	impl_viewport_labels_draw(
		viewport, camera, origin, imageSize, impl_viewport_cut(viewport),
		FLT_MAX, viewport.labels
	);
	impl_viewport_crosshair_draw(viewport, camera, origin, imageSize);
	impl_viewport_status_draw(viewport, origin, imageSize);
	impl_viewport_minimap_draw(viewport, camera, origin, imageSize, false);
	ImGui::SetCursorScreenPos(ImVec2(origin.x + 8.0f, origin.y + 8.0f));
	ImGui::Text("floor %d (w/s)", viewport.level);
	if (viewport.hasPick) {
		ImGui::SetCursorScreenPos(ImVec2(origin.x + 8.0f, origin.y + 28.0f));
		ImGui::Text("pick %.2f %.2f", viewport.pick.x, viewport.pick.z);
	}
	ImGui::SetCursorScreenPos(ImVec2(origin.x + 8.0f, origin.y + 48.0f));
	ImGui::SetNextItemWidth(120.0f);
	f32 degrees = viewport.pitch * (180.0f / std::numbers::pi_v<f32>);
	bool const sliding = ImGui::SliderFloat(
		"angle", &degrees, skImplViewportPitchMin, skImplViewportPitchMax,
		"%.0f deg"
	);
	if (sliding) {
		viewport.pitch = degrees * (std::numbers::pi_v<f32> / 180.0f);
	}
	ImGui::End();
}

auto csim::viewport_view_set(
	Viewport & viewport,
	ViewportView const & view
) -> void
{
	viewport.view = view;
}

auto csim::viewport_panel_firstperson(Viewport & viewport) -> void
{
	ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
	bool const open = ImGui::Begin("View [First person]");
	ImGui::PopStyleVar();
	viewport.firstActive = false;
	if (!open) {
		ImGui::End();
		return;
	}

	// -- only a person or a camera can be looked through, for now
	if (viewport.view.kind == ViewportViewKind::None) {
		ImGui::SetCursorPos(ImVec2(8.0f, 8.0f));
		ImGui::TextUnformatted("no compatible view");
		ImGui::End();
		return;
	}

	// -- draw
	viewport.firstActive = true;
	ImVec2 const avail = ImGui::GetContentRegionAvail();
	bool const capture = (
		!viewport.capturePath.empty() && viewport.captureFirst
	);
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
	impl_viewport_resize(viewport.first, viewport.samples, size);
	ImplViewportPass const pass = impl_viewport_pass_first(
		viewport, imageSize.x / imageSize.y
	);
	impl_viewport_draw(viewport, viewport.first, pass);
	ImVec2 const origin = ImGui::GetCursorScreenPos();
	ImGui::Image(
		static_cast<ImTextureID>(viewport.first.colorTexture),
		imageSize,
		ImVec2(0.0f, 1.0f),
		ImVec2(1.0f, 0.0f)
	);

	// -- holding right looks around, and letting go snaps back to where the
	//    target faces
	ImGui::SetCursorScreenPos(origin);
	ImGui::SetNextItemAllowOverlap();
	ImGui::InvisibleButton(
		"look", imageSize, ImGuiButtonFlags_MouseButtonRight
	);
	if (
		ImGui::IsItemActive()
		&& ImGui::IsMouseDragging(ImGuiMouseButton_Right, 0.0f)
	) {
		ImGuiIO const & io = ImGui::GetIO();
		viewport.lookYaw -= io.MouseDelta.x * skImplViewportLookPerPixel;
		viewport.lookPitch = f32_clamp(
			viewport.lookPitch - io.MouseDelta.y * skImplViewportLookPerPixel,
			-skImplViewportLookPitchMax,
			skImplViewportLookPitchMax
		);
	} else {
		viewport.lookYaw = 0.0f;
		viewport.lookPitch = 0.0f;
	}

	// -- over the image
	f32 const above = static_cast<f32>(viewport.view.level + 1);
	f32 const cut = above * viewport.levelHeight - skImplViewportSlabCut;
	impl_viewport_labels_draw(
		viewport, pass.camera, origin, imageSize, cut,
		skImplViewportFirstText, viewport.labelsFirst
	);
	impl_viewport_crosshair_at(
		origin + imageSize * 0.5f, origin, imageSize
	);
	impl_viewport_first_controls(viewport, origin);
	impl_viewport_status_draw(viewport, origin, imageSize);
	impl_viewport_minimap_draw(
		viewport, pass.camera, origin, imageSize, true
	);
	ImGui::End();
}
