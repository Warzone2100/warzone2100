// SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-WZ2100-GPL-3.0-Section-7-1.0-or-later

/*
	This file is part of Warzone 2100.
	Copyright (C) 2026  Warzone 2100 Project (https://github.com/Warzone2100)

	Warzone 2100 is free software: you can redistribute it and/or modify
	it under the terms of the GNU General Public License as published by
	the Free Software Foundation, either version 3 of the License, or
	(at your option) any later version.

	Additional terms under Section 7 of the GNU General Public License
	version 3 apply to this file: version 1.0 of the Warzone 2100
	additional terms, or (at your option) any later version, as published
	by the Warzone 2100 Project. They are provided in COPYING.SECTION7 in
	the top-level directory of the source distribution. This notice must
	be kept intact.

	Warzone 2100 is distributed in the hope that it will be useful,
	but WITHOUT ANY WARRANTY; without even the implied warranty of
	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
	GNU General Public License for more details.

	You should have received a copy of the GNU General Public License
	along with Warzone 2100. If not, see <https://www.gnu.org/licenses/>.
*/
/** @file menuscene_studio.h
 * The studio renderer: draws a unit (and anything else made of parts) in the Design Bay's studio - its lighting rig,
 * shadow atlas, reflective floor, volumetric light, particles, depth of field and composite.
 *
 * It knows nothing about the title screen: everything it draws comes in a StudioFrame, and the surfaces it draws
 * with in StudioSurfaces. The title screen (menuscene.cpp) fills both each frame.
 */

#pragma once

#include "lib/framework/frame.h"
#include "lib/framework/vector.h" // (before glm: enables the swizzles)
#include "lib/ivis_opengl/gfx_api.h"
#include "lib/ivis_opengl/ivisdef.h"

#include "menuscene_unit.h"

#include <glm/glm.hpp>

#include <array>
#include <vector>

namespace gfx_api
{
	class RenderPassContext;
}

namespace menuscene
{

/// The studio lighting rig, in world space (display referred values)
struct StudioRig
{
	glm::vec3 keyDir = glm::normalize(glm::vec3(0.55f, 0.78f, 0.5f)); // upper left (screen right is world -x)
	glm::vec3 keyColor = glm::vec3(0.96f, 0.88f, 0.78f);
	float wrap = 0.35f;
	glm::vec3 fillDir = glm::normalize(glm::vec3(-0.85f, 0.2f, 0.35f));
	glm::vec3 fillColor = glm::vec3(0.16f, 0.22f, 0.30f);
	glm::vec3 rimColor = glm::vec3(0.26f, 0.46f, 0.64f);
	float rimPower = 4.0f;
	glm::vec3 skyAmbient = glm::vec3(0.40f, 0.43f, 0.50f);
	glm::vec3 groundAmbient = glm::vec3(0.20f, 0.18f, 0.16f);
	float environment = 0.8f;        ///< softbox reflections
	glm::vec3 holoColor = glm::vec3(0.35f, 0.85f, 1.0f);
	float scanlineFrequency = 0.32f;
	float microDetail = 0.07f;       ///< cast-metal grain
	float bumpHeight = 0.9f;         ///< world units per unit of texture luminance
	float aoStrength = 0.85f;
	float keyAngularRadius = 0.045f; ///< tangent: how fast the key shadow softens with distance
	float floorReflectivity = 0.5f;
	glm::vec3 beamColor = glm::vec3(0.62f, 0.72f, 0.92f); ///< the back light's haze
	float beamDensity = 0.09f;       ///< per unit radius
	float hazeNoise = 0.f;           ///< 0..1: drifting noise in the haze (0 = even)
	float hazeScale = 0.8f;          ///< the noise's frequency, per unit radius
	float hazeDrift = 0.12f;         ///< its drift, unit radii per second
	int cookie = 0;                  ///< a patterned key light (and beam): 0 none, 1 slats, 2 grid
	float cookieStripes = 9.f;       ///< across the key light's view
	float cookieSoftness = 0.35f;
	float cookieDepth = 0.5f;        ///< how dark the dark bands are
};

/// The composite's grade (applied to the tonemapped scene)
struct StudioGrade
{
	float contrast = 0.22f;    ///< an S-curve's strength
	float saturation = 1.06f;
	float splitTone = 1.f;     ///< cool shadows / warm highlights
	float exposure = 1.f;
	float vignette = 0.24f;
	float grain = 0.016f;
	glm::vec3 tint = glm::vec3(1.f); ///< a final color multiplier
	float scanlines = 0.f;     ///< 0..1: a retro look
	float glitch = 0.f;        ///< 0..1: horizontal bands tear sideways
};

/// What a quality level buys
struct QualitySettings
{
	uint32_t atlasSize = 0;  ///< the key light shadow map's side (0 = no shadow atlas: no soft shadows, sky occlusion or volumetrics)
	int domeCount = 0;       ///< sky-visibility directions
	int volumeSteps = 0;     ///< volumetric light ray-march steps (0 = the painted shaft)
	bool reflection = false; ///< the reflective floor
	bool glossyFloor = false; ///< the reflection blurs with height (drawn in a pass of its own: studioDrawReflection)
	bool dof = false;        ///< depth of field
	int dofTaps = 0;
	bool lensEffects = false; ///< lens dirt and chromatic aberration in the composite
	bool antiAliasing = false; ///< SMAA on the scene (in the title graph: TitleSceneSmaa*)
	bool contactShading = false; ///< where parts meet and in creases, shaded from the scene's depth (TitleSceneDetail)
	bool settledAccumulation = false; ///< settled and still, frames blend into a supersampled image (TitleSceneAccum)
	bool boundedSky = false;  ///< the sky occlusion only near the unit (beyond, it fades out and isn't looked up)
};

struct CameraFrame
{
	glm::mat4 view = glm::mat4(1.f);
	glm::mat4 proj = glm::mat4(1.f);
	glm::mat4 viewProj = glm::mat4(1.f);
	glm::vec3 position = glm::vec3(0.f, 0.f, 400.f);
	glm::vec3 target = glm::vec3(0.f);
	glm::vec3 right = glm::vec3(1.f, 0.f, 0.f);
	float uiWidth = 1.f;
	float uiHeight = 1.f;
	float aspect = 1.f;
	float nearPlane = 1.f;
	float farPlane = 1000.f;
	bool valid = false;

	/// UI coordinates of a world point (false if behind the camera)
	bool project(const glm::vec3& world, glm::vec2& out) const;
};

/// One model to draw (one part of a unit, or a prop)
struct PartDraw
{
	PartKind kind = PartKind::Body;
	int slot = 0;
	TurretKind turretKind = TurretKind::Weapon; ///< (mounts and turrets)
	bool leaving = false;
	glm::vec3 anchor = glm::vec3(0.f); ///< world space center of the part
	const iIMDShape* shape = nullptr;
	glm::mat4 matrix = glm::mat4(1.f);
	float materialize = 1.f;
	float holo = 0.f;
	float alpha = 1.f;
	float flash = 0.f;
	float seed = 0.f;
	bool castsShadow = true;
	bool hero = true;    ///< the unit on show (false: the set around it - drawn with a little distance haze)
	float haze = -1.f;   ///< distance haze, 0..1 (-1: none on the unit on show, a little on the rest)
	int teamColour = -1; ///< palette index (-1: the frame's)
	float damage = 0.f;  ///< scorching
	float ember = 0.f;   ///< glowing embers in the scorch
	glm::vec4 tint = glm::vec4(0.f);        ///< rgb: a metal finish's color (gold), a: amount (0: the model's own)
	glm::vec4 emissive = glm::vec4(0.f);    ///< rgb: glow, a = 1: only the texture's bright texels glow (0: all)
	glm::vec4 flashColour = glm::vec4(0.f); ///< rgb: the lock-on flash's color, a: amount (0: the rim and hologram colors)
	bool attachment = false; ///< a small model fixed to the part `kind` / `slot` (never labeled)
	glm::vec4 slice = glm::vec4(0.f); ///< fabrication: x = 1 below the plane, -1 above (0 = all), y = plane height (world), z = glow width
};

enum class ParticleKind : uint8_t
{
	Dust,      ///< motes drifting through the light (additive, scaled by the frame's ambient amount)
	Spark,     ///< falls and bounces on the floor, stretched along its velocity (additive)
	WeldSpark, ///< a spark that cools as it flies: white-yellow, orange, dark red
	Smoke,     ///< rises, slows and spreads, alpha blended, lit by the point light (intensity = opacity)
	Gust,      ///< dust blown along the floor (a VTOL's engines lighting): slows down, additive
	Confetti,  ///< a scrap of paper fluttering down, tumbling and catching the light (alpha blended)
	Petal,     ///< a blossom petal drifting down (as confetti, but an oval, slower and swaying more)
	Firework,  ///< a firework's spark: bursts out, slows, droops and twinkles out (additive)
};

/// How a kind of particle moves, fades and draws
struct ParticleStyle
{
	enum class Motion : uint8_t { Swirl, Ballistic, Rise, Drag, Flutter, Burst };
	enum class Fade : uint8_t { Sine, Quadratic, SmokePuff, Hold };
	enum class Shape : uint8_t { Dot, Paper, Oval };
	Motion motion = Motion::Swirl;
	Fade fade = Fade::Sine;
	bool alphaBlended = false;   ///< (otherwise additive)
	bool stretch = false;        ///< stretched along its velocity
	bool ambientScaled = false;  ///< scaled by StudioFrame::ambient
	bool cools = false;          ///< its color cools towards dark red over its life
	bool ceiling = false;        ///< removed above the ceiling (studioUpdateParticles)
	bool twinkle = false;        ///< flickers as it fades
	bool keyLit = false;         ///< bright in the key light, dim in the shadows the parts cast (dust)
	Shape shape = Shape::Dot;    ///< (Paper and Oval are lit pieces of paper, alpha blended, that tumble)
	float sway = 0.f;            ///< (Flutter) how far it sways, world units per second
};
const ParticleStyle& particleStyle(ParticleKind kind);
/// How faded a particle is (1: fully visible) at `t` (0..1 of its life)
float particleFade(const ParticleStyle& style, float t);

struct Particle
{
	ParticleKind kind = ParticleKind::Dust;
	uint8_t group = 0;   ///< who spawned it (to remove them together)
	glm::vec3 pos = glm::vec3(0.f);
	glm::vec3 vel = glm::vec3(0.f);
	glm::vec3 colour = glm::vec3(1.f);
	float size = 1.f;
	float age = 0.f;
	float life = 1.f;
	float intensity = 1.f;
	float growth = 0.f;  ///< size added per second (smoke)
	float phase = 0.f;   ///< tumble angle (paper), radians
	float phaseRate = 0.f;
};

/// Ages and moves the particles, and removes the expired ones (and those with a ceiling above `ceiling`)
void studioUpdateParticles(std::vector<Particle>& particles, double now, float dt, float ceiling);

/// An additive, texture-animated model: turned to face the camera (the game's repair flash), or placed by a matrix
/// (a VTOL's exhaust)
struct SpriteDraw
{
	const iIMDShape* shape = nullptr;
	bool billboard = true;
	glm::vec3 pos = glm::vec3(0.f);     ///< (billboard)
	float scale = 1.f;                  ///< (billboard)
	glm::mat4 matrix = glm::mat4(1.f);  ///< (not billboard) model -> world
	float intensity = 1.f;
	int frame = 0;
};

/// A local light (the Repair Bay's arc)
struct StudioPointLight
{
	glm::vec3 position = glm::vec3(0.f);
	glm::vec3 colour = glm::vec3(0.f);
	float radius = 0.f; ///< 0: off
};

/// A disc in the sky (a moon): faces the camera, behind everything
struct SkyDisc
{
	glm::vec3 pos = glm::vec3(0.f);
	float radius = 0.f;
	glm::vec3 colour = glm::vec3(1.f);
	glm::vec3 haloColour = glm::vec3(0.f); ///< a soft glow around it (additive)
};

/// Everything the studio renderer draws in one frame
struct StudioFrame
{
	CameraFrame camera;
	StudioRig rig;
	StudioGrade grade;
	QualitySettings quality;

	std::vector<PartDraw> draws;
	std::vector<Particle> particles;
	std::vector<SpriteDraw> sprites;
	std::vector<SkyDisc> skyDiscs;
	StudioPointLight pointLight;
	StudioPointLight glowLight; ///< a second local light (a VTOL's engines)

	float radius = 10.f;      ///< the unit's framed size: light extents, depth of field
	float coverRadius = 10.f; ///< what the shadow maps cover (>= radius: a part that just grew is never outside them)
	float centerY = 0.f;      ///< the unit's framed center height
	glm::vec3 contactCenter = glm::vec3(0.f); ///< the contact shadow under the unit
	float contactRadius = 40.f;
	float contactFade = 0.f;  ///< 0..1: the contact shadow fades as the unit rises off the floor
	/// The other units' contact shadows (several units on show, up to gfx_api::MENU_CONTACT_MAX): xz = center,
	/// y = fade (0 = full strength), w = radius
	std::vector<glm::vec4> contacts;
	/// What is on show reaches this many times as far from the axis as one unit (several units: more than 1).
	/// The pad, the lit volume and the shadow maps grow with it.
	/// What goes by a unit's size - the grid, the reflection's fade, the contact shading - goes by `radius`.
	float spread = 1.f;
	/// A ring on the floor around one of the units (a formation's highlight): xz = center, y = intensity (0: none),
	/// w = radius
	glm::vec4 ring = glm::vec4(0.f);

	float explode = 0.f;      ///< 0..1: the exploded view (widens the lit volume and the focus)
	/// A light sweep: a bright bar passing over the unit (and faintly the pad), along `sweepDir` through `sweepCenter`
	struct Sweep
	{
		float amount = 0.f;   ///< 0: none
		glm::vec3 center = glm::vec3(0.f);
		glm::vec3 dir = glm::vec3(1.f, 0.f, 0.f);
		float position = 0.f; ///< along dir, from the center (world)
		float halfWidth = 10.f;
		glm::vec3 colour = glm::vec3(1.f);
	} sweep;
	/// A focus pull (depth of field): 0 = focused on the unit as a whole, 1 = on `focusPoint`, `focusRange` deep
	float focusPull = 0.f;
	glm::vec3 focusPoint = glm::vec3(0.f);
	float focusRange = 10.f;
	float dim = 0.f;          ///< 0..1: dims the studio (behind a centered screen)
	float fade = 0.f;         ///< 0..1: the whole image fades to black (the composite: a cut in minimal motion)
	float fog = 0.f;          ///< extra fog
	float ambient = 1.f;      ///< dust / light breathing amount
	int teamColour = 0;
	double time = 0.0;        ///< seconds (shader animation)
	float accumWeight = 1.f;  ///< this frame's weight in the settled accumulation's running mean (1: a copy)
	bool minimalMotion = false;
	float hexPulse = -1.f;    ///< seconds since the floor's hex grid last pulsed (a design completed), < 0: none
};

/// What the shadow atlas's sky-visibility maps hold from earlier frames (the caller keeps one per atlas: their target
/// is loaded, not cleared). They are then refreshed a few per frame while the shadow casters move slowly, all at once
/// when they move fast, and not at all while nothing moves. Without one, they are all drawn every frame (the key
/// light's map always is)
struct ShadowAtlasState
{
	// The layout it was drawn for (anything different: cleared and drawn whole)
	const gfx_api::abstract_texture* atlas = nullptr;
	uint32_t width = 0;
	uint32_t height = 0;
	uint64_t graphEpoch = 0;
	int domeCount = 0;
	bool valid = false;
	/// The sky views it holds (the lighting samples with these, until the casters' frame moves too far from them)
	glm::vec3 domeCenter = glm::vec3(0.f);
	float domeExtent = 0.f;
	/// The casters' state (a hash of their models and matrices) each map was drawn with: stale when it differs
	static constexpr size_t kMaxDome = 32; ///< (gfx_api::MENU_DOME_MAX)
	std::array<uint64_t, kMaxDome> tileCasters {};
	int nextTile = 0;
	/// Last frame's casters (models, and matrices), to measure how far they moved
	std::vector<const iIMDShape*> lastShapes;
	std::vector<glm::mat4> lastMatrices;

	/// This frame's sky views to redraw, chosen with the key light's map (drawn in a pass of their own)
	std::vector<int> pendingTiles;
	std::vector<glm::mat4> pendingViews;
	std::vector<glm::vec4> pendingTileTransforms;
	bool pendingClearAll = false;

	/// This frame (for the timing overlay)
	int viewsDrawn = 0;      ///< light views drawn (the key light counts one)
	float motionTexels = 0.f; ///< how far the casters moved since the last frame, in sky-map texels
	enum class Refresh : uint8_t { All, Some, None } refresh = Refresh::All;
};

/// The surfaces the studio draws with (owned by the caller's render graph)
struct StudioSurfaces
{
	ShadowAtlasState* atlasState = nullptr; ///< (optional: see ShadowAtlasState)
	gfx_api::abstract_texture* shadowAtlas = nullptr; ///< depth: the key light's map (S x S)
	uint32_t shadowAtlasWidth = 0;
	uint32_t shadowAtlasHeight = 0;
	gfx_api::abstract_texture* shadowDome = nullptr; ///< depth: the sky-visibility maps (S/2 x S)
	uint32_t shadowDomeWidth = 0;
	uint32_t shadowDomeHeight = 0;
	/// The glossy floor: the reflection at half resolution (from studioDrawReflection, its parts lit more simply: one
	/// filtered key shadow lookup, no sky visibility) and its blur, with their uv scale and clamp
	std::array<gfx_api::abstract_texture*, 2> reflection = {nullptr, nullptr};
	std::array<glm::vec4, 2> reflectionUv = {glm::vec4(1.f), glm::vec4(1.f)};
	bool hasReflection() const { return reflection[0] != nullptr && reflection[1] != nullptr; }
	/// The key light beam's haze is drawn at half resolution by a pass of its own (TitleSceneHaze): not by the
	/// background and the models
	bool hazePass = false;
	/// The floor's shadows from their half resolution pass (TitleSceneFloorShadow), and its uv scale and clamp
	gfx_api::abstract_texture* floorShadow = nullptr;
	glm::vec4 floorShadowUv = glm::vec4(0.f);
};

struct StudioDrawResult
{
	bool pipelinesBroken = false; ///< a pipeline failed to build (shader errors): the caller should fall back
};

/// Draws the studio into the current render pass: the swapchain (display referred, no shadows or reflection),
/// or a scene color target (with the shadow atlas, if `surfaces` has one, and the reflective floor)
StudioDrawResult studioDrawScene(const StudioFrame& frame, const StudioSurfaces& surfaces, bool directToSwapchain);
/// The floor reflection into its own target (the glossy floor): the mirrored parts and sprites. Its alpha codes the
/// reflected surface's height above the floor
void studioDrawReflection(const StudioFrame& frame, const StudioSurfaces& surfaces);
/// Draws every shadow-casting part into the shadow atlas (the current pass, a depth-only target)
/// Which of the shadow atlas to draw: the key light's map, or the sky-visibility maps
enum class ShadowAtlasPart : uint8_t { Key, Dome };
void studioDrawShadowAtlas(const StudioFrame& frame, const StudioSurfaces& surfaces, ShadowAtlasPart part);
/// Depth of field: reads the scene color and depth
void studioDrawDof(const StudioFrame& frame, const gfx_api::RenderPassContext& passCtx);
void studioDrawDetail(const StudioFrame& frame, const gfx_api::RenderPassContext& passCtx);
/// The key light beam's haze at half resolution (the scene's depth, then the shadow atlas)
void studioDrawHaze(const StudioFrame& frame, const StudioSurfaces& surfaces, const gfx_api::RenderPassContext& passCtx);
/// The floor's shadows at half resolution (from the shadow atlas)
void studioDrawFloorShadow(const StudioFrame& frame, const StudioSurfaces& surfaces, const gfx_api::RenderPassContext& passCtx);
/// The lens dirt and the anamorphic streaks at a quarter of the resolution (from the glow level)
void studioDrawLensFx(const StudioFrame& frame, const gfx_api::RenderPassContext& passCtx);
/// The contact shading at half resolution (from the scene's depth)
void studioDrawContact(const StudioFrame& frame, const gfx_api::RenderPassContext& passCtx);
void studioDrawAccum(const StudioFrame& frame, const gfx_api::RenderPassContext& passCtx);
/// The (tonemapped) scene into the target: grade, vignette, grain, lens dirt (from the optional glow read)
void studioDrawComposite(const StudioFrame& frame, const gfx_api::RenderPassContext& passCtx);
/// Releases the renderer's GPU resources
void studioRenderShutdown();

} // namespace menuscene
