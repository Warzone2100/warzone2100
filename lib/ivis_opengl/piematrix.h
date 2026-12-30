/*
	This file is part of Warzone 2100.
	Copyright (C) 1999-2004  Eidos Interactive
	Copyright (C) 2005-2020  Warzone 2100 Project

	Warzone 2100 is free software; you can redistribute it and/or modify
	it under the terms of the GNU General Public License as published by
	the Free Software Foundation; either version 2 of the License, or
	(at your option) any later version.

	Warzone 2100 is distributed in the hope that it will be useful,
	but WITHOUT ANY WARRANTY; without even the implied warranty of
	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
	GNU General Public License for more details.

	You should have received a copy of the GNU General Public License
	along with Warzone 2100; if not, write to the Free Software
	Foundation, Inc., 51 Franklin St, Fifth Floor, Boston, MA 02110-1301 USA
*/

#ifndef _pieMatrix_h
#define _pieMatrix_h

#include "lib/ivis_opengl/piedef.h"
#include <glm/fwd.hpp>

/// The 3D scene is laid out for a window of this height, then scaled to the real one.
/// Every window shows the same view from top to bottom, and a wider one shows more at the sides.
constexpr float PIE_SCENE_LAYOUT_HEIGHT = 720.f;

int32_t pie_RotateProjectWithPerspective(const Vector3i *v3d, const glm::mat4 &perspectiveViewMatrix, Vector2i *v2d);
const glm::mat4& pie_PerspectiveGet();
const glm::mat4& pie_SkyboxPerspectiveGet();
const glm::mat4& pie_UIPerspectiveGet();
glm::mat4 pie_PerspectiveGetConstrained(float zNear, float zFar);
/// How much the camera scales the world up, before it moves back by its distance
float pie_GetSceneScale();
/// The size on screen, in the interface's pixels, of something in the 3D scene.
/// \param worldSize  its size in world units
/// \param depth      the projected z component, from pie_RotateProjectWithPerspective
float pie_GetSceneSizeOnScreen(float worldSize, float depth);
/// Sets the point that the models in the interface are drawn around
void pie_SetGeometricOffset(int x, int y);
void pie_Begin3DScene();
void pie_BeginInterface();
float pie_getPerspectiveZFar();
float pie_getPerspectiveZClose();

#endif
