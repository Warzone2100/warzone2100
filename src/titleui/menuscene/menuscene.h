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
/** @file menuscene.h
 * The "Design Bay": the animated 3D main-menu backdrop.
 *
 * A tank is assembled from its components (propulsion, body, weapon mounts and weapons) behind the menu,
 * shown on a turntable, split into an exploded view, and swapped one component at a time to show off
 * unit design. Only the few component models it needs are loaded, straight from the stats files
 * (no stats system, objects or map), and everything it loads goes away with the frontend data.
 *
 * Rendering (menuscene_render.cpp):
 * - Direct: drawn into the swapchain inside the Backdrop pass.
 * - Offscreen: drawn into the scene color by title-screen render-graph passes, then composited,
 *   with a blurred copy that menu panels draw as frosted glass (menuBackdrop_GetBlur).
 *   Depending on the Menu Background Quality, the offscreen path also adds a shadow atlas pass (the key
 *   light's soft shadow, and sky-visibility maps for ambient occlusion), a reflective floor, volumetric
 *   light and a depth of field pass. The HDR tonemap and bloom follow the HDR Lighting / Bloom options.
 *   The composite grades the image and adds the lens effects (vignette, grain, lens dirt).
 *
 * The menu layout tells the scene where it can draw (MenuSceneLayoutHints).
 * On a frame no menu layout gives hints for (the start-up, a screen still in the old style), a stub derives them.
 */

#pragma once

#include "lib/framework/frame.h"
#include "lib/framework/vector.h" // (before glm: enables the swizzles)
#include "lib/framework/types.h"
#include "lib/framework/geometry.h"
#include "lib/ivis_opengl/gfx_api.h"
#include "lib/ivis_opengl/pietypes.h"

#include "../../warzoneconfig.h"

#include <optional>
#include <string>
#include <utility>
#include <vector>

/// A few units standing together: what a menu screen (ex. a setup screen) can ask the scene to show instead of the
/// Design Bay's showcase. The scene arranges them, frames them from higher up (about as the game's camera sees a
/// battlefield), and follows every change as it comes - units added, removed or changed (only what changed is built
/// again). The Design Bay's unit becomes the first of them. When no screen asks any more, the scene moves back.
struct MenuSceneFormation
{
	struct Unit
	{
		std::string body;                 ///< component ids, as in the stats
		std::string propulsion;
		std::vector<std::string> weapons; ///< the turrets: weapons, or one system turret (a sensor, repair turret, commander)
		int teamColour = -1;              ///< palette index (-1: one picked for it)

		bool operator==(const Unit& o) const
		{
			return body == o.body && propulsion == o.propulsion && weapons == o.weapons && teamColour == o.teamColour;
		}
	};
	std::vector<Unit> units; ///< up to MENU_SCENE_FORMATION_MAX (in their places: the first is the formation's lead)
	int highlight = -1;      ///< a unit to pick out (an index into `units`, -1: none)
	/// The camera frames at least this many units' room (of the largest's size), so one or two units don't fill the
	/// view, and a formation whose size changes keeps its scale (0: the units there are)
	size_t frameAtLeast = 0;

	bool operator==(const MenuSceneFormation& o) const { return units == o.units && highlight == o.highlight && frameAtLeast == o.frameAtLeast; }
};
/// The units a formation shows at most (any more are left out)
constexpr size_t MENU_SCENE_FORMATION_MAX = 5;

/// Where the menu layout lets the scene draw, and how much attention it should draw to itself
struct MenuSceneLayoutHints
{
	enum class Focus : uint8_t
	{
		Showcase,   ///< main menu: the full Design Bay cycle
		Background, ///< a large centered screen is open: settle to an assembled tank, ambient motion only
		Hidden,     ///< nothing is visible behind the UI (or a map preview owns the backdrop): pause
	};

	WzRect sceneRect;              ///< area (in UI coordinates) the scene owns
	std::vector<WzRect> occluders; ///< menu bands / panels / overlays (UI coordinates)
	Focus focus = Focus::Showcase;
	bool mirrored = false;         ///< reserved for a future RTL-mirrored layout
	bool valid = false;
	/// Show these units instead of the showcase (with the Showcase focus: the scene is live, not dimmed)
	std::optional<MenuSceneFormation> formation;
};

/// Optional cues from the menu (for a menu-reactive scene)
enum class MenuSceneCue : uint8_t
{
	None,
	Campaign,
	Multiplayer,
	Options,
};

// Lifecycle (called by the frontend)
/// Called once per title-loop iteration, before the frame is drawn
void menuScene_Update();
/// Drops every model / texture reference (call before the frontend releases its data)
void menuScene_Shutdown();
/// The Menu Background option changed (applies live)
void menuScene_OptionChanged();

/// The Design Bay will show on the title screen (wanted, supported, and the title is where the game is)
bool menuScene_WillShow();
/// The Design Bay is the title's backdrop (wanted and supported), wherever the game is
bool menuScene_Wanted();
/// Start-up, behind the loading screen: get the Design Bay ready - its catalog, its render path, its surfaces for
/// the quality in use - and start building its pipelines (menuScene_PrewarmStep). False if it won't show.
bool menuScene_Prepare();
/// Build the Design Bay's pipelines (and load its first design's models) for about `budgetMs`, true once done
bool menuScene_PrewarmStep(uint32_t budgetMs);
/// Whether the title scene's passes draw this frame (or keep the image they hold), asked by the passes as they record.
/// They also draw when a surface was reallocated since the update.
bool menuScene_DrawsThisFrame();
/// Build all the Design Bay's pipelines now (after a quality change: not as they first show)
void menuScene_PrewarmAll();
/// Draws (or, readied, will draw) through the title scene passes: for the topology of the title as it will show
bool menuScene_PreparedOffscreen();

// Layout contract
void menuScene_SetLayoutHints(const MenuSceneLayoutHints& hints);
void menuScene_OnMenuHover(MenuSceneCue cue);

// Queries used by the renderer / render graph
/// The scene is drawing this frame (any render path)
bool menuScene_IsActive();
/// The scene draws through the title render-graph passes (offscreen + frosted glass)
bool menuScene_UsesOffscreenPasses();
/// The offscreen path draws its shadow atlas pass
bool menuScene_WantsShadowPass();
/// The shadow atlas size wanted (the key light map's side, 0 = none)
uint32_t menuScene_ShadowAtlasSize();
/// Whether the offscreen path wants its depth of field pass
bool menuScene_WantsDof();
/// Whether the key light beam's haze is drawn at half resolution, in a pass of its own (the detail pass adds it)
bool menuScene_WantsHaze();
/// Whether the floor's shadows (the key light's and the sky visibility) are drawn at half resolution, in a pass of
/// their own (the background samples them)
bool menuScene_WantsFloorShadow();
/// Whether the lens dirt and the anamorphic streaks are drawn at a quarter of the resolution, in a pass of their own
/// (the composite samples them)
bool menuScene_WantsLensFx();
/// Whether the offscreen path wants its detail pass (contact shading and creases: Medium, High and Live)
bool menuScene_WantsDetail();
/// Whether the offscreen path wants its settled accumulation (a supersampled image while settled and still)
bool menuScene_WantsAccumulation();
/// Whether the scene wants its blur surfaces allocated
bool menuScene_WantsBlurSurfaces();
/// The glossy floor: its reflection in a target of its own, blurred (Medium and High)
bool menuScene_WantsGlossyFloor();
/// Anti-aliasing (SMAA) on the scene (Medium and High)
bool menuScene_WantsAntiAliasing();
/// Whether the scene redraws this frame (false: it holds the last frame, as a throttled background)
bool menuScene_ShouldRedrawThisFrame();
/// Whether the scene cannot run on this system (the option is shown unavailable)
bool menuScene_Unsupported();

// Rendering entry points (record functions)
void menuScene_RecordDirect();      ///< draw into the current (swapchain) pass - Direct path
void menuScene_RecordShadow();      ///< draw the shadow-casting parts into the shadow map (split: the key light's)
void menuScene_RecordShadowDome();  ///< (split shadow atlas) draw them into the stale sky-visibility maps
void menuScene_RecordScene();       ///< draw into the offscreen scene color
void menuScene_RecordOverlay();     ///< captions and labels (TitleUI pass, below the widgets)

struct UiBoxStyle;

/// The blurred backdrop for frosted-glass panels
struct MenuBackdropBlur
{
	gfx_api::abstract_texture* texture = nullptr;
	glm::vec4 uvScaleClamp = glm::vec4(1.f, 1.f, 1.f, 1.f);
	glm::vec2 drawableSize = glm::vec2(1.f, 1.f);
};
/// The frosted-glass source, if the live scene provides one this frame
bool menuBackdrop_GetBlur(MenuBackdropBlur& out);
/// Draws a frosted-glass rectangle (UI coordinates) - a no-op if no blur source is available.
/// Returns true if drawn.
bool menuBackdrop_DrawFrostedRect(float x0, float y0, float x1, float y1, PIELIGHT tint, float tintAmount);
/// The same, cut to a styled box's shape (its shape, corners and soften: see UiBoxStyle in pieblitfunc.h)
bool menuBackdrop_DrawFrostedShape(float x0, float y0, float x1, float y1, PIELIGHT tint, float tintAmount, const UiBoxStyle& shape);

/// Command-line override for the Menu Background option (not saved)
void menuScene_SetCommandLineOverride(MENU_BACKGROUND_MODE mode);
/// Debug: the GPU timing overlay for this session (also the menuSceneTimings config key, not in the options)
void menuScene_SetTimingsOverride(bool enabled);
/// Debug: the timing overlay with the frame span and interval only, no pass timed (whose timestamps may cost
/// something themselves), for this session (--menu-scene-timings-frame)
void menuScene_SetTimingsFrameOnlyOverride(bool enabled);
/// The most pixels the Design Bay draws (`width` x `height`, 0: no cap), for this session (--menu-scene-res-cap).
/// Beyond it, it draws a fraction of its targets (no less than half of each side), and the composite upscales it.
void menuScene_SetResolutionCap(uint32_t width, uint32_t height);
/// Command-line override for the Menu Background Quality option (not saved)
void menuScene_SetQualityOverride(MENU_SCENE_QUALITY quality);
/// Debug: a reproducible run for comparing captures. The scene steps a fixed time per update from a fixed seed,
/// draws nothing (the classic backdrop shows) until its time reaches `stopAt`, then freezes there and draws.
/// From `behindFrom` to `behindTo` (scene time, if set) it acts as if a centered screen were open (it settles).
void menuScene_SetCapture(double stopAt, uint32_t seed, double stepSeconds, double behindFrom = 0.0, double behindTo = 0.0);
/// Debug: show this occasion (an `occasions` id from menuscene.json, or "none"), whatever the date or the Seasonal
/// Surprises option (not saved)
void menuScene_SetOccasionOverride(const std::string& occasion);
/// The Occasion option (saved): always show this occasion, whatever the date ("": by the date). Shows it now
void menuScene_SetOccasion(const std::string& occasion);
/// What the Occasion option offers: (id, display name) - the occasions in menuscene/occasions.json
std::vector<std::pair<std::string, std::string>> menuScene_OccasionChoices();
/// Debug: pretend the local date and time is this (from then on, the clock runs from it). Returns false if `value`
/// is not YYYY-MM-DD[THH:MM]
bool menuScene_SetDateOverride(const std::string& value);
/// Debug: show the formation in this file on the title screen, as a setup screen would (a menu layout of tabs on the
/// left and a panel on the right). The file: { "show": [from, to] (or several: [[from, to], ...]), "steps": [ { "at":
/// seconds, "highlight": index, "units": [ { "body": id, "propulsion": id, "weapons": [ids], "team": index } ] } ] },
/// in scene seconds
void menuScene_SetFormationFile(const std::string& path);
/// The effective quality (Auto resolved)
MENU_SCENE_QUALITY menuScene_EffectiveQuality();
/// The effective mode (command-line override, then the option)
MENU_BACKGROUND_MODE menuScene_EffectiveMode();
/// The scene could not start on this system (falls back to the classic backdrop)
void menuScene_MarkUnsupported();
