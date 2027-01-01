// SPDX-License-Identifier: GPL-2.0-or-later

/*
	This file is part of Warzone 2100.
	Copyright (C) 1999-2004  Eidos Interactive
	Copyright (C) 2005-2026  Warzone 2100 Project (https://github.com/Warzone2100)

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

/*!
 * \file imdload.c
 *
 * Load IMD (.pie) files
 */

#include <string>
#include <unordered_map>
#include <unordered_set>
#include <array>
#include <cmath>
#include <limits>

#include "lib/framework/frame.h"
#include "lib/framework/string_ext.h"
#include "lib/framework/fixedpoint.h"
#include "lib/framework/file.h"
#include "lib/framework/physfs_ext.h"
#include "lib/framework/loading_task.h"
#include "lib/framework/resource_loading_controller.h"
#include "lib/framework/debug.h"

#include "mikktspace.h"
#include "lib/ivis_opengl/piematrix.h"
#include "lib/ivis_opengl/pienormalize.h"
#include "lib/ivis_opengl/piestate.h"
#include "lib/ivis_opengl/piepalette.h"

#include "ivisdef.h" // for imd structures
#include "imd.h" // for imd structures
#include "imdlinereader.h"
#include "imdvertexweld.h"
#include "tex.h" // texture page loading

#include <glm/vec4.hpp>
using Vector4f = glm::vec4;

// The maximum polygons for a model is influenced by several factors:
// 1. The vertexCount *must* be less than UINT16_MAX (65535), because this special vertex index value is treated as restarting the assembly of primitives in some cases (example: Vulkan on MoltenVK) - NOTE: we currently use index_type::u16 for our model VBO_INDEX buffers
// 2. Given how the game world and models are displayed, using a very large number of polygons is effectively a waste
//#define MAX_PIE_POLYGONS 21844 // floor((UINT16_MAX-1) / 3)
#define MAX_PIE_POLYGONS 8192
static_assert(MAX_PIE_POLYGONS <= ((UINT16_MAX-1) / 3), "MAX_PIE_POLYGONS must not currently exceed floor((UINT16_MAX-1) / 3)");
#define MAX_PIE_POINTS (MAX_PIE_POLYGONS * 3)
#define MAX_PIE_CONNECTORS 256
#define MAX_PIE_COORDINATE 16384.f // the sum of 3 squares must fit in an int
#define MAX_PIE_ANIM_FRAMES 1024

// Scale animation numbers from int to float
#define INT_SCALE       1000

typedef std::unordered_map<std::string, std::unique_ptr<iIMDBaseShape>> ModelMap;
static ModelMap models;
static std::unordered_set<std::string> modelsBeingLoaded;
static size_t currentTilesetIdx = 0;

static size_t modelLoadingErrors = 0;
static size_t modelTextureLoadingFailures = 0;

static std::unique_ptr<iIMDShape> iV_ProcessIMD(const WzString &filename, const char **ppFileData, const char *FileDataEnd, bool skipGPUData, bool skipDuplicateLoadChecks = false);
static bool _imd_load_level_textures(const iIMDShape& s, size_t tilesetIdx, iIMDShapeTextures& output);
static std::unique_ptr<iIMDShape> tryLoadDisplayModelInternal(const WzString &path, const WzString &filename, bool skipGPUupload, bool skipDuplicateLoadChecks = false);
static void modelPrefetchTexturesOfLoadedModel(iIMDBaseShape& baseModel);

iIMDShape::~iIMDShape()
{
	freeInternalResources();
}

void iIMDShape::freeInternalResources()
{
	free(shadowEdgeList);
	shadowEdgeList = nullptr;
	for (auto& buffer : buffers)
	{
		delete buffer;
		buffer = nullptr;
	}
}

iIMDShape& iIMDShape::operator=(iIMDShape&& other) noexcept
{
	if (this != &other)
	{
		// Release existing resources
		freeInternalResources();

		// Transfer resources from other
		std::swap(min, other.min);
		std::swap(max, other.max);
		std::swap(sradius, other.sradius);
		std::swap(radius, other.radius);
		std::swap(crossSection, other.crossSection);
		std::swap(ocen, other.ocen);
		std::swap(connectors, other.connectors);
		std::swap(flags, other.flags);
		std::swap(numFrames, other.numFrames);
		std::swap(animInterval, other.animInterval);
		std::swap(shadowEdgeList, other.shadowEdgeList);
		std::swap(nShadowEdges, other.nShadowEdges);
		std::swap(points, other.points);
		std::swap(polys, other.polys);
		std::swap(cornerNormals, other.cornerNormals);
		std::swap(altShadowPoints, other.altShadowPoints);
		std::swap(altShadowPolys, other.altShadowPolys);
		if (!altShadowPoints.empty() && !altShadowPolys.empty())
		{
			pShadowPoints = &altShadowPoints;
			pShadowPolys = &altShadowPolys;
		}
		else
		{
			pShadowPoints = &points;
			pShadowPolys = &polys;
		}
		std::swap(buffers, other.buffers);
		std::swap(vertexCount, other.vertexCount);
		std::swap(objanimdata, other.objanimdata);
		std::swap(objanimframes, other.objanimframes);
		std::swap(objanimtime, other.objanimtime);
		std::swap(objanimcycles, other.objanimcycles);
		std::swap(objanimpie, other.objanimpie);
		std::swap(interpolate, other.interpolate);
		std::swap(modelName, other.modelName);
		std::swap(modelLevel, other.modelLevel);
		std::swap(tilesetTextureFiles, other.tilesetTextureFiles);
		std::swap(next, other.next);
		std::swap(m_textures, other.m_textures);

		// Reset other's resources
		other.shadowEdgeList = nullptr;
		for (auto& buffer : other.buffers)
		{
			buffer = nullptr;
		}
	}
	return *this;
}

const iIMDShapeTextures& iIMDShape::getTextures() const
{
	if (!m_textures->initialized)
	{
		// Load the textures on-demand
		if (!_imd_load_level_textures(*this, currentTilesetIdx, *m_textures))
		{
			++modelTextureLoadingFailures;
		}
		m_textures->initialized = true;
	}

	return *m_textures.get();
}

PIELIGHT iIMDShape::getTeamColourForModel(int team) const
{
	return pal_GetTeamColour(team);
}

void iIMDShape::reloadTexturesIfLoaded()
{
	if (!m_textures->initialized)
	{
		return;
	}
	m_textures->texpage = iV_TEX_INVALID;
	m_textures->tcmaskpage = iV_TEX_INVALID;
	m_textures->normalpage = iV_TEX_INVALID;
	m_textures->specularpage = iV_TEX_INVALID;
	_imd_load_level_textures(*this, currentTilesetIdx, *m_textures);
	m_textures->initialized = true;
}

iIMDBaseShape::iIMDBaseShape(std::unique_ptr<iIMDShape> a, const WzString &path, const WzString &filename)
: min(a->min)
, max(a->max)
, sradius(a->sradius)
, radius(a->radius)
, ocen(a->ocen)
, connectors(a->connectors)
, path(path)
, filename(filename)
, m_displayModel(std::move(a))
{ }

iIMDBaseShape::~iIMDBaseShape()
{
	// currently nothing else to do
}

static void fixupDisplayModelForBaseModel(const iIMDBaseShape& baseModel, const std::unique_ptr<iIMDShape>& newDisplayModel)
{
	// first, some sanity checks
	const auto& baseModelConnectors = baseModel.connectors;
	if (newDisplayModel->connectors.size() < baseModelConnectors.size())
	{
		// override models should not have fewer connectors than the base model
		size_t prior_override_model_connectors_count = newDisplayModel->connectors.size();
		// to avoid crashes later, copy over the extra connectors from the base model
		for (size_t i = newDisplayModel->connectors.size(); i < baseModelConnectors.size(); ++i)
		{
			newDisplayModel->connectors.push_back(baseModelConnectors[i]);
		}
		// also output a log entry, so someone can know to fix the graphics override model
		const WzString& filename = baseModel.filename;
		debug(LOG_INFO, "Graphics override model %s is missing connectors (override connectors: %zu, base model connectors: %zu)", filename.toUtf8().c_str(), prior_override_model_connectors_count, baseModelConnectors.size());
	}
}

void iIMDBaseShape::replaceDisplayModel(std::unique_ptr<iIMDShape> newDisplayModel)
{
	fixupDisplayModelForBaseModel(*this, newDisplayModel);

	m_displayModel = std::move(newDisplayModel);
}

bool iIMDBaseShape::debugReloadDisplayModel()
{
	return debugReloadDisplayModelInternal(true);
}

bool iIMDBaseShape::debugReloadDisplayModelInternal(bool recurseAnimPie)
{
	ASSERT_OR_RETURN(false , m_displayModel != nullptr, "No display model??");

	// first, try to load a graphics override - at the same path but with a prefix
	auto newDisplayModel = tryLoadDisplayModelInternal(WZ_CURRENT_GRAPHICS_OVERRIDES_PREFIX "/" + path, filename, false, true);

	if (!newDisplayModel)
	{
		// load model from base path
		newDisplayModel = tryLoadDisplayModelInternal(path, filename, false, true);
	}

	if (!newDisplayModel)
	{
		debug(LOG_ERROR, "Failed to reload display model?: %s%s", path.toUtf8().c_str(), filename.toUtf8().c_str());
		return false;
	}

	fixupDisplayModelForBaseModel(*this, newDisplayModel);

	// swap out the display model - use move assignment to avoid invalidating any cached pointers to the displaymodel iIMDShape* (as this function is likely called at runtime)
	*m_displayModel = std::move(*newDisplayModel);

	// also reload the display models for any objanimpie in the newDisplayModel (as tryLoadDisplayModelInternal will not force-reload them if their names are equal to a previously-loaded model)
	if (recurseAnimPie)
	{
		for (int i = 0; i < ANIM_EVENT_COUNT; i++)
		{
			if (m_displayModel->objanimpie[i] != nullptr)
			{
				(m_displayModel->objanimpie[i])->debugReloadDisplayModelInternal(false);
			}
		}
	}

	return true;
}

size_t getModelLoadingErrorCount()
{
	return modelLoadingErrors;
}

size_t getModelTextureLoadingFailuresCount()
{
	return modelTextureLoadingFailures;
}

static size_t modelCacheGenerationCounter = 0;

size_t modelCacheGeneration()
{
	return modelCacheGenerationCounter;
}

void modelShutdown()
{
	modelEndTexturePrefetch();
	++modelCacheGenerationCounter;
	models.clear();
	modelsBeingLoaded.clear();
	modelLoadingErrors = 0;
	modelTextureLoadingFailures = 0;
}

void modelReloadAllModelTextures()
{
	std::unordered_set<size_t> texPagesToReloadFromDisk;
	enumerateLoadedModels([&texPagesToReloadFromDisk](const std::string &modelName, iIMDBaseShape &s){
		for (iIMDShape *pDisplayShape = s.mutableDisplayModel(); pDisplayShape != nullptr; pDisplayShape = pDisplayShape->next.get())
		{
			const iIMDShapeTextures& textures = pDisplayShape->getTextures();
			if (!textures.initialized)
			{
				continue;
			}
			std::array<size_t, 4> pages = {textures.texpage, textures.tcmaskpage, textures.normalpage, textures.specularpage};
			for (auto page : pages)
			{
				if (page != iV_TEX_INVALID)
				{
					texPagesToReloadFromDisk.insert(page);
				}
			}
		}
	});
	debugReloadTexturesFromDisk(texPagesToReloadFromDisk);
}

bool debugReloadDisplayModelsForBaseModel(iIMDBaseShape& baseModel)
{
	return baseModel.debugReloadDisplayModel();
}

void debugReloadAllDisplayModels()
{
	enumerateLoadedModels([](const std::string &modelName, iIMDBaseShape &s){
		s.debugReloadDisplayModelInternal(false);
	});
}

void modelUpdateTilesetIdx(size_t tilesetIdx)
{
	if (tilesetIdx == currentTilesetIdx)
	{
		return;
	}
	currentTilesetIdx = tilesetIdx;
	// reload all initialized model textures
	enumerateLoadedModels([](const std::string &modelName, iIMDBaseShape &s){
		for (iIMDShape *pDisplayShape = s.mutableDisplayModel(); pDisplayShape != nullptr; pDisplayShape = pDisplayShape->next.get())
		{
			pDisplayShape->reloadTexturesIfLoaded();
		}
	});
}

void enumerateLoadedModels(const std::function<void (const std::string& modelName, iIMDBaseShape& model)>& func)
{
	for (auto& keyvaluepair : models)
	{
		func(keyvaluepair.first, *keyvaluepair.second.get());
	}
}

static std::unique_ptr<iIMDShape> tryLoadDisplayModelInternal(const WzString &path, const WzString &filename, bool skipGPUupload, bool skipDuplicateLoadChecks)
{
	if (PHYSFS_exists(path + filename))
	{
		char *pFileData = nullptr, *fileEnd;
		UDWORD size = 0;
		if (!loadFile(WzString(path + filename).toUtf8().c_str(), &pFileData, &size))
		{
			debug(LOG_ERROR, "Failed to load model file: %s", WzString(path + filename).toUtf8().c_str());
			return nullptr;
		}
		fileEnd = pFileData + size;
		const char *pFileDataPt = pFileData;
		auto result = iV_ProcessIMD(filename, (const char **)&pFileDataPt, fileEnd, skipGPUupload, skipDuplicateLoadChecks);
		free(pFileData);
		return result;
	}
	return nullptr;
}

bool tryLoad(const WzString &path, const WzString &filename)
{
	if (!PHYSFS_exists(path + filename))
	{
		// base model does not exist
		return false;
	}

	// first, try to load a graphics override - at the same path but with a prefix
	auto graphics_override_model = tryLoadDisplayModelInternal(WZ_CURRENT_GRAPHICS_OVERRIDES_PREFIX "/" + path, filename, false);

	// try to load base model
	auto baseModel = tryLoadDisplayModelInternal(path, filename, (graphics_override_model != nullptr));
	if (!baseModel)
	{
		return false;
	}

	// create BaseShape from full (base) model (first level)
	// the iIMDBaseShape then "owns" the display model iIMDShape
	auto modelName = baseModel->modelName;
	auto baseInsertResult = models.insert(ModelMap::value_type(modelName.toUtf8(), std::make_unique<iIMDBaseShape>(std::move(baseModel), path, filename)));
	ASSERT_OR_RETURN(false, baseInsertResult.second, "%s: Loaded duplicate model? (%s)", filename.toUtf8().c_str(), modelName.toUtf8().c_str());
	// do NOT use baseModel after this point!

	if (graphics_override_model)
	{
		// there *is* a graphics override version of this model - swap out the base model's displayModel for the graphics override model
		baseInsertResult.first->second->replaceDisplayModel(std::move(graphics_override_model));
	}
	// (otherwise: no graphics override - just use the base model as the display model, the default)

	modelPrefetchTexturesOfLoadedModel(*baseInsertResult.first->second);
	return true;
}

const WzString &modelName(const iIMDShape *model)
{
	if (model != nullptr)
	{
		ASSERT(!model->modelName.isEmpty(), "An IMD pointer could not be backtraced to a filename!");
		if (model->modelName.isEmpty())
		{
			debug(LOG_INFO, "Found one");
		}
		return model->modelName;
	}
	ASSERT(false, "Null IMD pointer??");
	static WzString error;
	return error;
}

iIMDBaseShape *modelGet(const WzString &filename)
{
	WzString name(filename.toLower());
	auto it = models.find(name.toStdString());
	if (it != models.end())
	{
		return it->second.get(); // cached
	}
	if (!modelsBeingLoaded.insert(name.toStdString()).second)
	{
		debug(LOG_ERROR, "Recursive model reference: %s", name.toUtf8().c_str());
		++modelLoadingErrors;
		return nullptr;
	}
	const bool loaded = tryLoad("structs/", name) || tryLoad("misc/", name) || tryLoad("effects/", name)
	         || tryLoad("components/prop/", name) || tryLoad("components/weapons/", name)
	         || tryLoad("components/bodies/", name) || tryLoad("features/", name)
	         || tryLoad("misc/micnum/", name) || tryLoad("misc/minum/", name) || tryLoad("misc/mivnum/", name) || tryLoad("misc/researchimds/", name)
	         || tryLoad("menuscene/models/", name);
	modelsBeingLoaded.erase(name.toStdString());
	if (loaded)
	{
		return models.at(name.toStdString()).get();
	}
	debug(LOG_ERROR, "Could not find: %s", name.toUtf8().c_str());
	return nullptr;
}

typedef std::unordered_map<std::string, std::string> LevelTextureFilesMapping;
typedef std::array<LevelTextureFilesMapping, 3> LevelTextureFiles;

struct LevelSettings
{
	// TYPE
	optional<uint32_t> imd_flags;

	// INTERPOLATE
	optional<bool> interpolate;

	// TEXTURES
	LevelTextureFiles tilesetTextureFiles;
};

static bool _imd_load_texture_command(const WzString &filename, const IMD_Line &lineToProcess, const char* command, int value, int cnt, const char* expectedCommand, LevelSettings &levelSettings)
{
	if (strcmp(command, expectedCommand) != 0)
	{
		return false;
	}

	if (value < 0 || value >= levelSettings.tilesetTextureFiles.size())
	{
		debug(LOG_ERROR, "%s: %s first parameter (%d) is invalid", filename.toUtf8().c_str(), expectedCommand, value);
		return false;
	}

	const char* pRestOfLine = lineToProcess.lineContents.c_str() + cnt;
	char buffer[PATH_MAX] = {};

	/* the first parameter for textures is always ignored; which is why we ignore
	 * value read in above */

	if (sscanf(pRestOfLine, "%255s%n", buffer, &cnt) != 1)
	{
		debug(LOG_ERROR, "%s: Texture info corrupt: %s", filename.toUtf8().c_str(), buffer);
		return false;
	}

	// verify the extension is .png
	std::string outputFilename = buffer;
	if (!strEndsWith(outputFilename, ".png"))
	{
		debug(LOG_ERROR, "%s: Only png textures supported", filename.toUtf8().c_str());
		outputFilename.clear();
		return false;
	}

	levelSettings.tilesetTextureFiles[value][expectedCommand] = outputFilename;

	pRestOfLine += cnt;

	// ignoring old texture width / height directives (which were only for TEXTURE lines)

	return true;
}

static bool _imd_load_level_settings(const WzString &filename, const char **ppFileData, const char *FileDataEnd, int pieVersion, bool globalScope, LevelSettings &levelSettings)
{
	const char *pFileData = *ppFileData;
	char buffer[PATH_MAX] = {'\0'};
	int cnt = 0, value = 0, scanResult = 0;
	unsigned uvalue = 0;

	// Every line always starts with <string> <number>
	// The commands that this function handles (per-level options) are:
	// - TYPE
	// - INTERPOLATE
	// - TEXTURE
	// - TCMASK
	// - NORMALMAP
	// - SPECULARMAP
	// They are expected in the order above (although all lines are optional, except TYPE - which is currently required at the global scope)
	IMD_Line lineToProcess;

	// TYPE <hex number>
	if (!imdGetNextLine(pFileData, FileDataEnd, lineToProcess))
	{
		if (globalScope)
		{
			// TYPE is required in the global scope
			debug(LOG_ERROR, "%s: Expecting TYPE: %s", filename.toUtf8().c_str(), buffer);
			return false;
		}
		else
		{
			return true;
		}
	}
	if ((scanResult = sscanf(lineToProcess.lineContents.c_str(), "%255s %x", buffer, &uvalue)) != 2 || strncmp(buffer, "TYPE", 4) != 0)
	{
		if (globalScope)
		{
			// TYPE is required in the global scope
			debug(LOG_ERROR, "%s: Expecting TYPE: %s", filename.toUtf8().c_str(), buffer);
			return false;
		}
		else
		{
			// non-global scope does not require it - just continue looking for other commands
			lineToProcess.pNextLineBegin = pFileData; // reset to re-examine this line with the standard directive format
		}
	}
	else
	{
		// found TYPE
		levelSettings.imd_flags = uvalue;
	}

	auto getNextPossibleLevelSettingLine = [&]() -> bool {
		pFileData = lineToProcess.pNextLineBegin;
		*ppFileData = pFileData;
		if (!imdGetNextLine(pFileData, FileDataEnd, lineToProcess))
		{
			// no more lines
			return false;
		}
		scanResult = sscanf(lineToProcess.lineContents.c_str(), "%255s %d%n", buffer, &value, &cnt);
		if (scanResult != 2)
		{
			// does not fit format of level settings commands
			return false;
		}
		return true;
	};

	if (!getNextPossibleLevelSettingLine())
	{
		return true;
	}

	// INTERPOLATE
	if (strncmp(buffer, "INTERPOLATE", 11) == 0)
	{
		levelSettings.interpolate = (value > 0);
		if (!getNextPossibleLevelSettingLine())
		{
			return true;
		}
	}

	do {
		// TEXTURE
		if (_imd_load_texture_command(filename, lineToProcess, buffer, value, cnt, "TEXTURE", levelSettings))
		{
			if (!getNextPossibleLevelSettingLine())
			{
				return true;
			}
			if (pieVersion >= PIE_VER_4)
			{
				continue; // loop to allow multiple TEXTURE, TCMASK, NORMALMAP, and SPECULARMAP commands
			}
		}

		if (pieVersion >= PIE_VER_4)
		{
			// TCMASK (WZ 4.4+ only - earlier versions automatically generated a filename based on the TEXTURE filename)
			if (_imd_load_texture_command(filename, lineToProcess, buffer, value, cnt, "TCMASK", levelSettings))
			{
				if (!getNextPossibleLevelSettingLine())
				{
					return true;
				}
				if (pieVersion >= PIE_VER_4)
				{
					continue; // loop to allow multiple TEXTURE, TCMASK, NORMALMAP, and SPECULARMAP commands
				}
			}
		}

		// NORMALMAP
		if (_imd_load_texture_command(filename, lineToProcess, buffer, value, cnt, "NORMALMAP", levelSettings))
		{
			if (!getNextPossibleLevelSettingLine())
			{
				return true;
			}
			if (pieVersion >= PIE_VER_4)
			{
				continue; // loop to allow multiple TEXTURE, TCMASK, NORMALMAP, and SPECULARMAP commands
			}
		}

		// SPECULARMAP
		if (_imd_load_texture_command(filename, lineToProcess, buffer, value, cnt, "SPECULARMAP", levelSettings))
		{
			if (!getNextPossibleLevelSettingLine())
			{
				return true;
			}
			if (pieVersion >= PIE_VER_4)
			{
				continue; // loop to allow multiple TEXTURE, TCMASK, NORMALMAP, and SPECULARMAP commands
			}
		}

		// not one of the expected commands - exit loop
		break;

	} while (pieVersion >= PIE_VER_4); // there may be multiple TEXTURE, TCMASK, NORMALMAP, and SPECULARMAP commands when pieVersion >= PIE_VER_4

	return true;
}

/*!
 * Load shape level polygons
 * \param ppFileData Pointer to the data (usually read from a file)
 * \param s Pointer to shape level
 * \return false on error (memory allocation failure/bad file format), true otherwise
 */
static bool _imd_load_polys(const WzString &filename, const char **ppFileData, const char *FileDataEnd, iIMDShape *s, int pieVersion, const uint32_t npoints, bool shadowPolys = false)
{
	const char *pFileData = *ppFileData;
	IMD_Line lineToProcess;

	s->numFrames = 0;
	s->animInterval = 0;

	for (unsigned i = 0; i < s->polys.size(); i++)
	{
		iIMDPoly *poly = &s->polys[i];
		uint32_t flags, npnts;

		if (!imdGetNextLine(pFileData, FileDataEnd, lineToProcess))
		{
			// no more lines
			debug(LOG_ERROR, "File corrupt - could not read next polygon line (EOF)");
			return false;
		}

		IMD_LineFields fields(lineToProcess.lineContents);
		if (!fields.readHex(flags) || !fields.readUnsigned(npnts))
		{
			debug(LOG_ERROR, "(_load_polys) [poly %u] error loading flags and npoints", i);
			return false;
		}

		if (shadowPolys)
		{
			ASSERT_OR_RETURN(false, flags == 0, "Invalid polygon flags (%d) for SHADOWPOLYGONS", flags);
		}

		poly->flags = flags;
		ASSERT_OR_RETURN(false, npnts == 3, "Invalid polygon size (%d)", npnts);
		if (!fields.readUnsigned(poly->pindex[0]) || !fields.readUnsigned(poly->pindex[1]) || !fields.readUnsigned(poly->pindex[2]))
		{
			debug(LOG_ERROR, "failed reading triangle, point %d", i);
			return false;
		}

		// sanity check
		for (size_t pIdx = 0; pIdx < 3; pIdx++)
		{
			ASSERT_OR_RETURN(false, (poly->pindex[pIdx] < npoints), "Point index (%" PRIu32 ") exceeds max index (%" PRIu32 ")", poly->pindex[pIdx], (npoints - 1));
		}

		// calc poly normal
		{
			Vector3f p0, p1, p2;

			//assumes points already set
			p0.x = s->points[poly->pindex[0]].x;
			p0.y = s->points[poly->pindex[0]].y;
			p0.z = s->points[poly->pindex[0]].z;

			p1.x = s->points[poly->pindex[1]].x;
			p1.y = s->points[poly->pindex[1]].y;
			p1.z = s->points[poly->pindex[1]].z;

			p2.x = s->points[poly->pindex[2]].x;
			p2.y = s->points[poly->pindex[2]].y;
			p2.z = s->points[poly->pindex[2]].z;

			poly->normal = pie_SurfaceNormal3fv(p0, p1, p2);
		}

		// texture coord routine
		if (poly->flags & iV_IMD_TEX)
		{
			int nFrames, pbRate;
			float tWidth, tHeight;

			if (poly->flags & iV_IMD_TEXANIM)
			{
				if (!fields.readInt(nFrames) || !fields.readInt(pbRate) || !fields.readFloat(tWidth) || !fields.readFloat(tHeight))
				{
					debug(LOG_ERROR, "(_load_polys) [poly %u] error reading texanim data", i);
					return false;
				}

				ASSERT(tWidth > 0.0001f, "%s: texture width = %f", filename.toUtf8().c_str(), tWidth);
				ASSERT(tHeight > 0.f, "%s: texture height = %f (width=%f)", filename.toUtf8().c_str(), tHeight, tWidth);
				ASSERT(nFrames > 1, "%s: animation frames = %d", filename.toUtf8().c_str(), nFrames);
				ASSERT(pbRate > 0, "%s: animation interval = %d ms", filename.toUtf8().c_str(), pbRate);

				/* Must have same number of frames and same playback rate for all polygons */
				if (s->numFrames == 0)
				{
					s->numFrames = nFrames;
					s->animInterval = pbRate;
				}
				else
				{
					ASSERT(s->numFrames == nFrames,
					       "%s: varying number of frames within one PIE level: %d != %d",
					       filename.toUtf8().c_str(), nFrames, s->numFrames);
					ASSERT(s->animInterval == pbRate,
					       "%s: varying animation intervals within one PIE level: %d != %d",
					       filename.toUtf8().c_str(), pbRate, s->animInterval);
				}

				poly->texAnim.x = tWidth;
				poly->texAnim.y = tHeight;

				if (pieVersion < PIE_FLOAT_VER)
				{
					poly->texAnim.x /= OLD_TEXTURE_SIZE_FIX;
					poly->texAnim.y /= OLD_TEXTURE_SIZE_FIX;
				}
			}
			else
			{
				nFrames = 1;
				pbRate = 1;
				tWidth = 0.f;
				tHeight = 0.f;
				poly->texAnim.x = 0;
				poly->texAnim.y = 0;
			}

			for (unsigned j = 0; j < 3; j++)
			{
				float VertexU, VertexV;

				if (!fields.readFloat(VertexU) || !fields.readFloat(VertexV))
				{
					debug(LOG_ERROR, "(_load_polys) [poly %u] error reading tex outline", i);
					return false;
				}

				if (pieVersion < PIE_FLOAT_VER)
				{
					VertexU /= OLD_TEXTURE_SIZE_FIX;
					VertexV /= OLD_TEXTURE_SIZE_FIX;
				}

				Vector2f *c = &poly->texCoord[j];
				c->x = VertexU;
				c->y = VertexV;
			}
		}
		else
		{
			ASSERT_OR_RETURN(false, !(poly->flags & iV_IMD_TEXANIM), "Polygons with texture animation must have textures!");
		}

		pFileData = lineToProcess.pNextLineBegin;
	}

	*ppFileData = pFileData;

	return true;
}


static bool ReadPoints(const char **ppFileData, const char *FileDataEnd, iIMDShape &s)
{
	const char *pFileData = *ppFileData;
	IMD_Line lineToProcess;
	lineToProcess.pNextLineBegin = pFileData;

	for (Vector3f &points : s.points)
	{
		if (!imdGetNextLine(pFileData, FileDataEnd, lineToProcess))
		{
			// no more lines
			debug(LOG_ERROR, "File corrupt - could not read points (EOF)");
			return false;
		}
		IMD_LineFields fields(lineToProcess.lineContents);
		if (!fields.readFloat(points.x) || !fields.readFloat(points.y) || !fields.readFloat(points.z))
		{
			debug(LOG_ERROR, "File corrupt - could not read points");
			return false;
		}
		if (std::abs(points.x) > MAX_PIE_COORDINATE || std::abs(points.y) > MAX_PIE_COORDINATE || std::abs(points.z) > MAX_PIE_COORDINATE)
		{
			debug(LOG_ERROR, "File corrupt - point (%f, %f, %f) is too far from the origin", points.x, points.y, points.z);
			return false;
		}
		pFileData = lineToProcess.pNextLineBegin;
	}

	*ppFileData = pFileData;

	return true;
}

static void _imd_calc_bounds(iIMDShape &s, bool allLevels = false)
{
	int32_t xmax, ymax, zmax;
	double dx, dy, dz, rad_sq, rad, old_to_p_sq, old_to_p, old_to_new;
	double xspan, yspan, zspan, maxspan;
	Vector3f dia1, dia2, cen;
	Vector3f vxmin(0, 0, 0), vymin(0, 0, 0), vzmin(0, 0, 0),
	         vxmax(0, 0, 0), vymax(0, 0, 0), vzmax(0, 0, 0);

	s.max.x = s.max.y = s.max.z = -FP12_MULTIPLIER;
	s.min.x = s.min.y = s.min.z = FP12_MULTIPLIER;

	vxmax.x = vymax.y = vzmax.z = -FP12_MULTIPLIER;
	vxmin.x = vymin.y = vzmin.z = FP12_MULTIPLIER;

	// set up bounding data for minimum number of vertices
	const iIMDShape *pShapeLevel = &s;
	do {
		for (const Vector3f &p : pShapeLevel->points)
		{
			if (p.x > s.max.x)
			{
				s.max.x = static_cast<int>(p.x);
			}
			if (p.x < s.min.x)
			{
				s.min.x = static_cast<int>(p.x);
			}

			if (p.y > s.max.y)
			{
				s.max.y = static_cast<int>(p.y);
			}
			if (p.y < s.min.y)
			{
				s.min.y = static_cast<int>(p.y);
			}

			if (p.z > s.max.z)
			{
				s.max.z = static_cast<int>(p.z);
			}
			if (p.z < s.min.z)
			{
				s.min.z = static_cast<int>(p.z);
			}

			// for tight sphere calculations
			if (p.x < vxmin.x)
			{
				vxmin.x = p.x;
				vxmin.y = p.y;
				vxmin.z = p.z;
			}

			if (p.x > vxmax.x)
			{
				vxmax.x = p.x;
				vxmax.y = p.y;
				vxmax.z = p.z;
			}

			if (p.y < vymin.y)
			{
				vymin.x = p.x;
				vymin.y = p.y;
				vymin.z = p.z;
			}

			if (p.y > vymax.y)
			{
				vymax.x = p.x;
				vymax.y = p.y;
				vymax.z = p.z;
			}

			if (p.z < vzmin.z)
			{
				vzmin.x = p.x;
				vzmin.y = p.y;
				vzmin.z = p.z;
			}

			if (p.z > vzmax.z)
			{
				vzmax.x = p.x;
				vzmax.y = p.y;
				vzmax.z = p.z;
			}
		}

		pShapeLevel = pShapeLevel->next.get();
	} while (allLevels && pShapeLevel != nullptr);

	// no need to scale an IMD shape (only FSD)
	xmax = MAX(s.max.x, -s.min.x);
	ymax = MAX(s.max.y, -s.min.y);
	zmax = MAX(s.max.z, -s.min.z);

	s.radius = MAX(xmax, MAX(ymax, zmax));
	s.sradius = static_cast<int>(sqrtf(xmax * xmax + ymax * ymax + zmax * zmax));

	// the two largest spans
	const int spanX = s.max.x - s.min.x;
	const int spanY = s.max.y - s.min.y;
	const int spanZ = s.max.z - s.min.z;
	const int longestSpan = MAX(spanX, MAX(spanY, spanZ));
	const int shortestSpan = MIN(spanX, MIN(spanY, spanZ));
	const int middleSpan = spanX + spanY + spanZ - longestSpan - shortestSpan;
	s.crossSection = static_cast<int>(sqrtf(static_cast<float>(longestSpan) * static_cast<float>(MAX(middleSpan, 1))));

// START: tight bounding sphere

	// set xspan = distance between 2 points xmin & xmax (squared)
	dx = vxmax.x - vxmin.x;
	dy = vxmax.y - vxmin.y;
	dz = vxmax.z - vxmin.z;
	xspan = dx * dx + dy * dy + dz * dz;

	// same for yspan
	dx = vymax.x - vymin.x;
	dy = vymax.y - vymin.y;
	dz = vymax.z - vymin.z;
	yspan = dx * dx + dy * dy + dz * dz;

	// and ofcourse zspan
	dx = vzmax.x - vzmin.x;
	dy = vzmax.y - vzmin.y;
	dz = vzmax.z - vzmin.z;
	zspan = dx * dx + dy * dy + dz * dz;

	// set points dia1 & dia2 to maximally separated pair
	// assume xspan biggest
	dia1 = vxmin;
	dia2 = vxmax;
	maxspan = xspan;

	if (yspan > maxspan)
	{
		maxspan = yspan;
		dia1 = vymin;
		dia2 = vymax;
	}

	if (zspan > maxspan)
	{
		dia1 = vzmin;
		dia2 = vzmax;
	}

	// dia1, dia2 diameter of initial sphere
	cen.x = (dia1.x + dia2.x) / 2.f;
	cen.y = (dia1.y + dia2.y) / 2.f;
	cen.z = (dia1.z + dia2.z) / 2.f;

	// calc initial radius
	dx = dia2.x - cen.x;
	dy = dia2.y - cen.y;
	dz = dia2.z - cen.z;

	rad_sq = dx * dx + dy * dy + dz * dz;
	rad = sqrt((double)rad_sq);

	// second pass (find tight sphere)
	for (const Vector3f &p : s.points)
	{
		dx = p.x - cen.x;
		dy = p.y - cen.y;
		dz = p.z - cen.z;
		old_to_p_sq = dx * dx + dy * dy + dz * dz;

		// do r**2 first
		if (old_to_p_sq > rad_sq)
		{
			// this point outside current sphere
			old_to_p = sqrt((double)old_to_p_sq);
			// radius of new sphere
			rad = (rad + old_to_p) / 2.;
			// rad**2 for next compare
			rad_sq = rad * rad;
			old_to_new = old_to_p - rad;
			// centre of new sphere
			cen.x = static_cast<float>((rad * cen.x + old_to_new * p.x) / old_to_p);
			cen.y = static_cast<float>((rad * cen.y + old_to_new * p.y) / old_to_p);
			cen.z = static_cast<float>((rad * cen.z + old_to_new * p.z) / old_to_p);
		}
	}

	s.ocen = cen;

// END: tight bounding sphere
}

static bool _imd_load_points(const char **ppFileData, const char *FileDataEnd, iIMDShape &s, uint32_t npoints)
{
	ASSERT_OR_RETURN(false, npoints <= MAX_PIE_POINTS, "'POINTS' directive count (%" PRIu32") exceeds maximum supported (%d)", npoints, MAX_PIE_POINTS);
	//load the points then pass through a second time to setup bounding datavalues
	s.points.resize(npoints);

	// Read in points and remove duplicates (!)
	if (ReadPoints(ppFileData, FileDataEnd, s) == false)
	{
		s.points.clear();
		return false;
	}

	_imd_calc_bounds(s);

	return true;
}


/*!
 * Load shape level connectors
 * \param ppFileData Pointer to the data (usually read from a file)
 * \param s Pointer to shape level
 * \return false on error (memory allocation failure/bad file format), true otherwise
 * \pre ppFileData loaded
 * \pre s allocated
 * \post s->connectors populated
 */
bool _imd_load_connectors(const char **ppFileData, const char *FileDataEnd, unsigned int numConnectors, iIMDShape &s)
{
	const char *pFileData = *ppFileData;
	int cnt;
	IMD_Line lineToProcess;
	lineToProcess.pNextLineBegin = pFileData;
	Vector3i newVector(0, 0, 0);

	ASSERT_OR_RETURN(false, numConnectors <= MAX_PIE_CONNECTORS, "'CONNECTORS' directive count (%u) exceeds maximum supported (%d)", numConnectors, MAX_PIE_CONNECTORS);
	s.connectors.reserve(numConnectors);
	for (unsigned int i = 0; i < numConnectors; ++i)
	{
		if (!imdGetNextLine(pFileData, FileDataEnd, lineToProcess))
		{
			// no more lines
			debug(LOG_ERROR, "(_load_connectors) file corrupt - could not read any more lines (EOF)");
			return false;
		}
		if (sscanf(lineToProcess.lineContents.c_str(), "%d %d %d%n",                         &newVector.x, &newVector.y, &newVector.z, &cnt) != 3 &&
		    sscanf(lineToProcess.lineContents.c_str(), "%d%*[.0-9] %d%*[.0-9] %d%*[.0-9]%n", &newVector.x, &newVector.y, &newVector.z, &cnt) != 3)
		{
			debug(LOG_ERROR, "(_load_connectors) file corrupt -M");
			return false;
		}
		pFileData = lineToProcess.pNextLineBegin;
		s.connectors.push_back(newVector);
	}

	*ppFileData = pFileData;

	return true;
}

static std::string _imd_get_level_tileset_texture_file(const char* type, const LevelTextureFilesMapping& levelTilesetSettings, const LevelTextureFilesMapping& globalTilesetSettings)
{
	// 1.) try the level tileset settings
	auto it_level_tileset_texture = levelTilesetSettings.find(type);
	if (it_level_tileset_texture != levelTilesetSettings.end() && !it_level_tileset_texture->second.empty())
	{
		return it_level_tileset_texture->second;
	}
	// 2.) fall back to the global tileset settings
	auto it_global_tileset_texture = globalTilesetSettings.find(type);
	if (it_global_tileset_texture != globalTilesetSettings.end() && !it_global_tileset_texture->second.empty())
	{
		return it_global_tileset_texture->second;
	}
	return {};
}

static void _imd_determine_tileset_texture_files(iIMDShape& s, const LevelSettings &globalLevelSettings, const LevelSettings &levelSettings)
{
	for (size_t tilesetIdx = 0; tilesetIdx < s.tilesetTextureFiles.size(); ++tilesetIdx)
	{
		const auto& globalTilesetSettings = globalLevelSettings.tilesetTextureFiles[tilesetIdx];
		const auto& levelTilesetSettings = levelSettings.tilesetTextureFiles[tilesetIdx];

		s.tilesetTextureFiles[tilesetIdx].texfile = _imd_get_level_tileset_texture_file("TEXTURE", levelTilesetSettings, globalTilesetSettings);
		s.tilesetTextureFiles[tilesetIdx].tcmaskfile = _imd_get_level_tileset_texture_file("TCMASK", levelTilesetSettings, globalTilesetSettings);
		s.tilesetTextureFiles[tilesetIdx].normalfile = _imd_get_level_tileset_texture_file("NORMALMAP", levelTilesetSettings, globalTilesetSettings);
		s.tilesetTextureFiles[tilesetIdx].specfile = _imd_get_level_tileset_texture_file("SPECULARMAP", levelTilesetSettings, globalTilesetSettings);
	}
}

struct ImdResolvedLevelTextureFiles
{
	std::string diffuseFile;
	optional<std::string> tcmaskFile;
	optional<std::string> normalFile;
	optional<std::string> specularFile;
};

static bool imdResolveLevelTextureFiles(const iIMDShape& s, size_t tilesetIdx, ImdResolvedLevelTextureFiles& resolved)
{
	const auto& defaultSettings = s.tilesetTextureFiles[0];
	const auto& tilesetSettings = s.tilesetTextureFiles[tilesetIdx];

	const TilesetTextureFiles* pLevelSettingsToUseForTextures = (!tilesetSettings.texfile.empty()) ? &tilesetSettings : &defaultSettings;
	if (pLevelSettingsToUseForTextures->texfile.empty())
	{
		return false;
	}

	resolved.diffuseFile = pLevelSettingsToUseForTextures->texfile;

	const TilesetTextureFiles* pLevelSettingsToUseForTCMask = (!tilesetSettings.tcmaskfile.empty()) ? &tilesetSettings : &defaultSettings;
	if (!pLevelSettingsToUseForTCMask->tcmaskfile.empty())
	{
		resolved.tcmaskFile = pLevelSettingsToUseForTCMask->tcmaskfile;
	}
	else if (s.flags & iV_IMD_TCMASK)
	{
		// BACKWARDS-COMPATIBILITY (PIE 2/3 compatibility)
		std::string tcmask_name = pie_MakeTexPageTCMaskName(pLevelSettingsToUseForTextures->texfile.c_str());
		tcmask_name += ".png";
		resolved.tcmaskFile = std::move(tcmask_name);
	}

	const TilesetTextureFiles* pLevelSettingsToUseForNormals = (!tilesetSettings.normalfile.empty()) ? &tilesetSettings : &defaultSettings;
	if (!pLevelSettingsToUseForNormals->normalfile.empty())
	{
		resolved.normalFile = pLevelSettingsToUseForNormals->normalfile;
	}

	const TilesetTextureFiles* pLevelSettingsToUseForSpecular = (!tilesetSettings.specfile.empty()) ? &tilesetSettings : &defaultSettings;
	if (!pLevelSettingsToUseForSpecular->specfile.empty())
	{
		resolved.specularFile = pLevelSettingsToUseForSpecular->specfile;
	}

	return true;
}

static void imdAssignLoadedLevelTexturePages(iIMDShapeTextures& output, size_t texpage, const optional<size_t>& tcmaskpage, const optional<size_t>& normalpage, const optional<size_t>& specpage)
{
	output.texpage = texpage;
	output.tcmaskpage = tcmaskpage.value_or(iV_TEX_INVALID);
	output.normalpage = normalpage.value_or(iV_TEX_INVALID);
	output.specularpage = specpage.value_or(iV_TEX_INVALID);
}

static bool _imd_load_level_textures(const iIMDShape& s, size_t tilesetIdx, iIMDShapeTextures& output)
{
	ImdResolvedLevelTextureFiles resolved;
	if (!imdResolveLevelTextureFiles(s, tilesetIdx, resolved))
	{
		return true;
	}

	const WzString &filename = s.modelName;
	optional<size_t> texpage = iV_GetTexture(resolved.diffuseFile.c_str(), gfx_api::texture_type::game_texture);
	ASSERT_OR_RETURN(false, texpage.has_value(), "%s could not load tex page %s", filename.toUtf8().c_str(), resolved.diffuseFile.c_str());

	optional<size_t> tcmaskpage;
	if (resolved.tcmaskFile.has_value())
	{
		debug(LOG_TEXTURE, "Loading tcmask %s for %s", resolved.tcmaskFile->c_str(), filename.toUtf8().c_str());
		tcmaskpage = iV_GetTexture(resolved.tcmaskFile->c_str(), gfx_api::texture_type::alpha_mask);
		ASSERT_OR_RETURN(false, tcmaskpage.has_value(), "%s could not load tcmask %s", filename.toUtf8().c_str(), resolved.tcmaskFile->c_str());
	}

	optional<size_t> normalpage;
	if (resolved.normalFile.has_value())
	{
		debug(LOG_TEXTURE, "Loading normal map %s for %s", resolved.normalFile->c_str(), filename.toUtf8().c_str());
		normalpage = iV_GetTexture(resolved.normalFile->c_str(), gfx_api::texture_type::normal_map);
		ASSERT_OR_RETURN(false, normalpage.has_value(), "%s could not load tex page %s", filename.toUtf8().c_str(), resolved.normalFile->c_str());
	}

	optional<size_t> specpage;
	if (resolved.specularFile.has_value())
	{
		debug(LOG_TEXTURE, "Loading specular map %s for %s", resolved.specularFile->c_str(), filename.toUtf8().c_str());
		specpage = iV_GetTexture(resolved.specularFile->c_str(), gfx_api::texture_type::specular_map);
		ASSERT_OR_RETURN(false, specpage.has_value(), "%s could not load tex page %s", filename.toUtf8().c_str(), resolved.specularFile->c_str());
	}

	imdAssignLoadedLevelTexturePages(output, texpage.value(), tcmaskpage, normalpage, specpage);
	return true;
}

LoadingTask<> imdLoadLevelTexturesTask(
	ResourceLoadingController& controller,
	const iIMDShape& s,
	size_t tilesetIdx,
	iIMDShapeTextures& output)
{
	ImdResolvedLevelTextureFiles resolved;
	if (!imdResolveLevelTextureFiles(s, tilesetIdx, resolved))
	{
		co_return load_ok();
	}

	// s and output belong to a model, which modelShutdown() may free while a texture loads
	const size_t cacheGeneration = modelCacheGenerationCounter;
	const WzString &filename = s.modelName;
	const auto texpageResult = co_await iV_GetTextureTask(controller, resolved.diffuseFile.c_str(), gfx_api::texture_type::game_texture);
	if (modelCacheGenerationCounter != cacheGeneration)
	{
		co_return load_fail();
	}
	CORO_ASSERT_OR_RETURN(load_fail(), texpageResult.has_value() && texpageResult->has_value(), "%s could not load tex page %s", filename.toUtf8().c_str(), resolved.diffuseFile.c_str());
	optional<size_t> texpage = texpageResult.value();
	optional<size_t> tcmaskpage;
	optional<size_t> normalpage;
	optional<size_t> specpage;

	if (resolved.tcmaskFile.has_value())
	{
		debug(LOG_TEXTURE, "Loading tcmask %s for %s", resolved.tcmaskFile->c_str(), filename.toUtf8().c_str());
		const auto tcmaskpageResult = co_await iV_GetTextureTask(controller, resolved.tcmaskFile->c_str(), gfx_api::texture_type::alpha_mask);
		if (modelCacheGenerationCounter != cacheGeneration)
		{
			co_return load_fail();
		}
		CORO_ASSERT_OR_RETURN(load_fail(), tcmaskpageResult.has_value() && tcmaskpageResult->has_value(), "%s could not load tcmask %s", filename.toUtf8().c_str(), resolved.tcmaskFile->c_str());
		tcmaskpage = tcmaskpageResult.value();
	}

	if (resolved.normalFile.has_value())
	{
		debug(LOG_TEXTURE, "Loading normal map %s for %s", resolved.normalFile->c_str(), filename.toUtf8().c_str());
		const auto normalpageResult = co_await iV_GetTextureTask(controller, resolved.normalFile->c_str(), gfx_api::texture_type::normal_map);
		if (modelCacheGenerationCounter != cacheGeneration)
		{
			co_return load_fail();
		}
		CORO_ASSERT_OR_RETURN(load_fail(), normalpageResult.has_value() && normalpageResult->has_value(), "%s could not load tex page %s", filename.toUtf8().c_str(), resolved.normalFile->c_str());
		normalpage = normalpageResult.value();
	}

	if (resolved.specularFile.has_value())
	{
		debug(LOG_TEXTURE, "Loading specular map %s for %s", resolved.specularFile->c_str(), filename.toUtf8().c_str());
		const auto specpageResult = co_await iV_GetTextureTask(controller, resolved.specularFile->c_str(), gfx_api::texture_type::specular_map);
		if (modelCacheGenerationCounter != cacheGeneration)
		{
			co_return load_fail();
		}
		CORO_ASSERT_OR_RETURN(load_fail(), specpageResult.has_value() && specpageResult->has_value(), "%s could not load tex page %s", filename.toUtf8().c_str(), resolved.specularFile->c_str());
		specpage = specpageResult.value();
	}

	imdAssignLoadedLevelTexturePages(output, texpage.value(), tcmaskpage, normalpage, specpage);
	co_return load_ok();
}

// While set, the tileset whose model textures are being prefetched: models loaded meanwhile add their pages
static optional<size_t> texturePrefetchTilesetIdx;

// The texture pages imdLoadLevelTexturesTask() loads for this model's display shapes, in the order it loads them
void modelAppendTextureRequests(iIMDBaseShape& baseModel, size_t tilesetIdx, std::vector<TexturePageRequest>& requests)
{
	for (iIMDShape *pDisplayShape = baseModel.mutableDisplayModel(); pDisplayShape != nullptr; pDisplayShape = pDisplayShape->next.get())
	{
		ImdResolvedLevelTextureFiles resolved;
		if (pDisplayShape->m_textures->initialized || !imdResolveLevelTextureFiles(*pDisplayShape, tilesetIdx, resolved))
		{
			continue;
		}
		auto appendIfSet = [&requests](optional<std::string>& file, gfx_api::texture_type textureType) {
			if (file.has_value())
			{
				requests.push_back({std::move(file.value()), textureType});
			}
		};
		requests.push_back({std::move(resolved.diffuseFile), gfx_api::texture_type::game_texture});
		appendIfSet(resolved.tcmaskFile, gfx_api::texture_type::alpha_mask);
		appendIfSet(resolved.normalFile, gfx_api::texture_type::normal_map);
		appendIfSet(resolved.specularFile, gfx_api::texture_type::specular_map);
	}
}

// A model was loaded: prefetch its textures too, if a prefetch is on
static void modelPrefetchTexturesOfLoadedModel(iIMDBaseShape& baseModel)
{
	if (!texturePrefetchTilesetIdx.has_value())
	{
		return;
	}
	std::vector<TexturePageRequest> requests;
	modelAppendTextureRequests(baseModel, texturePrefetchTilesetIdx.value(), requests);
	iV_PrefetchMoreTexturePages(std::move(requests));
}

void modelPrefetchTextures(size_t tilesetIdx)
{
	texturePrefetchTilesetIdx = tilesetIdx;
	// The texture pages preloadAllModelTexturesTask() loads (for the models loaded so far), in the order it loads them
	std::vector<TexturePageRequest> requests;
	for (auto& keyvaluepair : models)
	{
		modelAppendTextureRequests(*keyvaluepair.second.get(), tilesetIdx, requests);
	}
	iV_PrefetchTexturePages(std::move(requests));
}

void modelEndTexturePrefetch()
{
	texturePrefetchTilesetIdx.reset();
	iV_EndTexturePagePrefetch();
}

LoadingTask<> preloadAllModelTexturesTask(ResourceLoadingController& controller)
{
	// Decode and compress the pages in the background, ahead of the loads below (which still add them, in order)
	modelPrefetchTextures(currentTilesetIdx);
	struct EndPrefetch
	{
		~EndPrefetch() { modelEndTexturePrefetch(); }
	} endPrefetch;

	// A model loaded while this task is suspended may rehash models, so iterate a copy of the pointers
	std::vector<iIMDBaseShape *> baseModels;
	baseModels.reserve(models.size());
	for (auto& keyvaluepair : models)
	{
		baseModels.push_back(keyvaluepair.second.get());
	}
	const size_t cacheGeneration = modelCacheGenerationCounter;

	for (iIMDBaseShape *pBaseModel : baseModels)
	{
		for (iIMDShape *pDisplayShape = pBaseModel->mutableDisplayModel(); pDisplayShape != nullptr; pDisplayShape = pDisplayShape->next.get())
		{
			if (pDisplayShape->m_textures->initialized)
			{
				continue;
			}

			const bool loaded = static_cast<bool>(co_await imdLoadLevelTexturesTask(controller, *pDisplayShape, currentTilesetIdx, *pDisplayShape->m_textures));
			if (modelCacheGenerationCounter != cacheGeneration)
			{
				debug(LOG_ERROR, "The models were released while their textures were loading");
				co_return load_fail();
			}
			if (!loaded)
			{
				++modelTextureLoadingFailures;
				continue;
			}
			pDisplayShape->m_textures->initialized = true;
		}

		co_await controller.yieldFrame();
		if (modelCacheGenerationCounter != cacheGeneration)
		{
			debug(LOG_ERROR, "The models were released while their textures were loading");
			co_return load_fail();
		}
	}

	if (modelTextureLoadingFailures > 0)
	{
		co_return load_fail();
	}

	co_return load_ok();
}

// performance hack
static std::vector<gfx_api::gfxFloat> vertices;
static std::vector<gfx_api::gfxFloat> normals;
static std::vector<gfx_api::gfxFloat> texcoords; // texcoords + texAnim
static std::vector<gfx_api::gfxFloat> tangents;
static std::vector<uint16_t> indices; // size is npolys * 3 * numFrames
static uint16_t vertexCount = 0;
static ImdVertexWelder vertexWelder; // used when a level has no NORMALS

static bool ReadNormals(const char **ppFileData, const char *FileDataEnd, std::vector<Vector3f> &pie_level_normals, uint32_t num_normal_lines)
{
	const char *pFileData = *ppFileData;
	IMD_Line lineToProcess;
	lineToProcess.pNextLineBegin = pFileData;
	Vector3f *pNormals = nullptr;

	for (size_t normalLine = 0; normalLine < num_normal_lines; ++normalLine)
	{
		if (!imdGetNextLine(pFileData, FileDataEnd, lineToProcess))
		{
			// no more lines
			debug(LOG_ERROR, "File corrupt - could not read normals (EOF)");
			return false;
		}
		pNormals = &pie_level_normals[normalLine * 3];
		IMD_LineFields fields(lineToProcess.lineContents);
		for (size_t i = 0; i < 3; ++i)
		{
			if (!fields.readFloat(pNormals[i].x) || !fields.readFloat(pNormals[i].y) || !fields.readFloat(pNormals[i].z))
			{
				debug(LOG_ERROR, "File corrupt - could not read normal(%zu) from normals line: %zu", i, normalLine);
				return false;
			}
		}
		pFileData = lineToProcess.pNextLineBegin;
	}

	*ppFileData = pFileData;

	return true;
}

static bool _imd_load_normals(const char **ppFileData, const char *FileDataEnd, std::vector<Vector3f> &pie_level_normals, uint32_t num_normal_lines)
{
   ASSERT_OR_RETURN(false, num_normal_lines <= MAX_PIE_POLYGONS, "'NORMALS' directive count (%" PRIu32") exceeds maximum supported (%" PRIu32")", num_normal_lines, MAX_PIE_POLYGONS);

   // We only support triangles!
   pie_level_normals.resize(static_cast<size_t>(num_normal_lines) * 3);

   if (ReadNormals(ppFileData, FileDataEnd, pie_level_normals, num_normal_lines) == false)
   {
	   pie_level_normals.clear();
	   return false;
   }

   return true;
}

static inline uint16_t addVertex(iIMDShape &s, size_t i, const iIMDPoly *p, size_t polyIdx, std::vector<Vector3f> &pie_level_normals)
{
	const Vector3f* normal;

 	// Do not weld for for models with normals, those are presumed to be correct. Otherwise, it will break tangents
 	if (pie_level_normals.empty())
 	{
		normal = &p->normal;
		// See if we already have this defined, if so, return reference to it.
		const Vector3f &point = s.points[p->pindex[i]];
		const auto welded = vertexWelder.add({p->texCoord[i].x, p->texCoord[i].y, p->texAnim.x, p->texAnim.y,
		                                      point.x, point.y, point.z, normal->x, normal->y, normal->z});
		if (!welded.second)
		{
			return welded.first;
		}
	}
	else
	{
		normal = &pie_level_normals[polyIdx * 3 + i];
	}

	// We don't have it, add it.
	normals.emplace_back(normal->x);
 	normals.emplace_back(normal->y);
 	normals.emplace_back(normal->z);
	texcoords.emplace_back(p->texCoord[i].x);
	texcoords.emplace_back(p->texCoord[i].y);
	texcoords.emplace_back(p->texAnim.x);
	texcoords.emplace_back(p->texAnim.y);
	vertices.emplace_back(s.points[p->pindex[i]].x);
	vertices.emplace_back(s.points[p->pindex[i]].y);
	vertices.emplace_back(s.points[p->pindex[i]].z);
	vertexCount++;

	return vertexCount - 1;
}

// MikkTSpace tangent generation
//
// MikkTSpace is the reference implementation used by Blender, Substance, xNormal,
// and Marmoset, so tangent frames now agree between the tools that bake normal
// maps and the engine that renders them.
//
// WZ texture coordinates have V pointing DOWN the image (PNGs are uploaded
// without a vertical flip - see png_util_*.cpp), while MikkTSpace assumes the
// standard convention. We therefore hand it V-flipped coordinates below. T is
// unaffected by that flip, and B = dP/dv changes sign, which reproduces exactly
// the -dP/dv bitangent the shaders need for ordinary OpenGL-convention
// ("green up") normal maps. Doing it this way keeps the standard convention
// end-to-end and lets the shader use the plain
//     bitangent = w * cross(normal, tangent)
// reconstruction, with w taken straight from MikkTSpace's fSign.

/// Separate triangles for MikkTSpace: corner k of triangle i is element 3i + k of each array
struct MikkTriangles
{
	const float *positions = nullptr; ///< 3 per corner
	const float *normals = nullptr;   ///< 3 per corner
	const float *texcoords = nullptr; ///< `texcoordStride` per corner, u and v first
	size_t texcoordStride = 2;
	float *tangents = nullptr;        ///< 4 per corner, written
	size_t triangles = 0;
};

static inline const MikkTriangles& mikkTriangles(const SMikkTSpaceContext *context)
{
	return *static_cast<const MikkTriangles *>(context->m_pUserData);
}

static inline size_t mikkCorner(int iFace, int iVert)
{
	return static_cast<size_t>(iFace) * 3 + static_cast<size_t>(iVert);
}

static int mikkGetNumFaces(const SMikkTSpaceContext *context)
{
	return static_cast<int>(mikkTriangles(context).triangles);
}

static int mikkGetNumVerticesOfFace(const SMikkTSpaceContext *, const int)
{
	return 3; // the loader triangulates on read
}

static void mikkGetPosition(const SMikkTSpaceContext *context, float fvPosOut[], const int iFace, const int iVert)
{
	const float *position = mikkTriangles(context).positions + mikkCorner(iFace, iVert) * 3;
	fvPosOut[0] = position[0];
	fvPosOut[1] = position[1];
	fvPosOut[2] = position[2];
}

static void mikkGetNormal(const SMikkTSpaceContext *context, float fvNormOut[], const int iFace, const int iVert)
{
	const float *normal = mikkTriangles(context).normals + mikkCorner(iFace, iVert) * 3;
	fvNormOut[0] = normal[0];
	fvNormOut[1] = normal[1];
	fvNormOut[2] = normal[2];
}

static void mikkGetTexCoord(const SMikkTSpaceContext *context, float fvTexcOut[], const int iFace, const int iVert)
{
	const MikkTriangles& mesh = mikkTriangles(context);
	const float *texcoord = mesh.texcoords + mikkCorner(iFace, iVert) * mesh.texcoordStride;
	fvTexcOut[0] = texcoord[0];
	fvTexcOut[1] = 1.f - texcoord[1]; // V flip - see the note above
}

static void mikkSetTSpaceBasic(const SMikkTSpaceContext *context, const float fvTangent[], const float fSign, const int iFace, const int iVert)
{
	float *tangent = mikkTriangles(context).tangents + mikkCorner(iFace, iVert) * 4;
	tangent[0] = fvTangent[0];
	tangent[1] = fvTangent[1];
	tangent[2] = fvTangent[2];
	tangent[3] = fSign;
}

/// Writes `mesh.tangents`. Corners whose texture gives no direction, like those of a triangle whose texture is
/// stretched to a line, get one at right angles to their normal. False if MikkTSpace fails.
static bool mikkGenerate(MikkTriangles& mesh)
{
	SMikkTSpaceInterface mikkInterface = {};
	mikkInterface.m_getNumFaces = mikkGetNumFaces;
	mikkInterface.m_getNumVerticesOfFace = mikkGetNumVerticesOfFace;
	mikkInterface.m_getPosition = mikkGetPosition;
	mikkInterface.m_getNormal = mikkGetNormal;
	mikkInterface.m_getTexCoord = mikkGetTexCoord;
	mikkInterface.m_setTSpaceBasic = mikkSetTSpaceBasic;

	SMikkTSpaceContext mikkContext = {};
	mikkContext.m_pInterface = &mikkInterface;
	mikkContext.m_pUserData = &mesh;

	// Degenerate triangles (zero area, or collapsed UVs) are handled internally:
	// their vertices inherit the tangent space of neighbouring good triangles.
	if (!genTangSpaceDefault(&mikkContext))
	{
		debug(LOG_WARNING, "MikkTSpace tangent generation failed");
		return false;
	}

	// A degenerate triangle with no good neighbor is left without a direction
	for (size_t corner = 0; corner < mesh.triangles * 3; ++corner)
	{
		float *tangent = mesh.tangents + corner * 4;
		const glm::vec3 normal(mesh.normals[corner * 3], mesh.normals[corner * 3 + 1], mesh.normals[corner * 3 + 2]);
		glm::vec3 direction(tangent[0], tangent[1], tangent[2]);
		direction -= normal * glm::dot(normal, direction);
		const float length = glm::length(direction);
		if (std::isfinite(length) && length > 1e-4f)
		{
			continue;
		}
		const glm::vec3 axis = (std::abs(normal.x) < 0.9f) ? glm::vec3(1.f, 0.f, 0.f) : glm::vec3(0.f, 0.f, 1.f);
		direction = glm::normalize(glm::cross(glm::cross(normal, axis), normal));
		if (!std::isfinite(direction.x))
		{
			direction = axis;
		}
		tangent[0] = direction.x;
		tangent[1] = direction.y;
		tangent[2] = direction.z;
		tangent[3] = (tangent[3] < 0.f) ? -1.f : 1.f;
	}
	return true;
}

// Returns false if tangents could not be generated, in which case the caller
// should not upload a tangent buffer (the model then renders without them)
static bool generateTangents()
{
	if (indices.empty() || vertexCount == 0)
	{
		return false;
	}

	// MikkTSpace returns its results UNINDEXED, and explicitly warns that
	// writing them through a pre-existing index list is wrong when that list
	// merges vertices. It is safe here only because addVertex() disables
	// welding whenever file normals are present, which is exactly the condition
	// under which tangents are generated - so `indices` is the identity
	// permutation and each (face, corner) maps to its own unique vertex.
	// Check it rather than trust it, so that enabling welding later fails
	// loudly (instead of producing quietly wrong tangent frames).
	ASSERT_OR_RETURN(false, indices.size() == static_cast<size_t>(vertexCount),
	                 "Tangent generation requires unwelded vertices (%zu indices, %u vertices)",
	                 indices.size(), static_cast<unsigned>(vertexCount));

	MikkTriangles mesh;
	mesh.positions = vertices.data();
	mesh.normals = normals.data();
	mesh.texcoords = texcoords.data();
	mesh.texcoordStride = 4;
	mesh.tangents = tangents.data();
	mesh.triangles = indices.size() / 3;
	return mikkGenerate(mesh);
}

std::vector<glm::vec4> iV_TriangleTangents(const std::vector<glm::vec3> &positions, const std::vector<glm::vec3> &cornerNormals, const std::vector<glm::vec2> &uvs)
{
	ASSERT_OR_RETURN({}, positions.size() % 3 == 0 && cornerNormals.size() == positions.size() && uvs.size() == positions.size(),
	                 "Mismatched triangles (%zu positions, %zu normals, %zu texture coordinates)", positions.size(), cornerNormals.size(), uvs.size());
	std::vector<glm::vec4> result(positions.size(), glm::vec4(0.f));
	if (positions.empty())
	{
		return result;
	}
	MikkTriangles mesh;
	mesh.positions = &positions[0].x;
	mesh.normals = &cornerNormals[0].x;
	mesh.texcoords = &uvs[0].x;
	mesh.texcoordStride = 2;
	mesh.tangents = &result[0].x;
	mesh.triangles = positions.size() / 3;
	if (!mikkGenerate(mesh))
	{
		result.clear();
	}
	return result;
}

/// Welds one level's polygons into vertices and uploads them, with tangents when the level has file normals.
/// Empty `pie_level_normals` means each polygon's face normal.
static void uploadLevelBuffers(iIMDShape &s, std::vector<Vector3f> &pie_level_normals, const WzString &filename, const std::string &key)
{
	vertexCount = 0;
	if (pie_level_normals.empty())
	{
		vertexWelder.reset(s.polys.size() * 3);
	}
	// Go through all polygons for each frame
	for (size_t npol = 0; npol < s.polys.size(); ++npol)
	{
		const iIMDPoly& p = s.polys[npol];
		// Do we already have the vertex data for this polygon?
		indices.emplace_back(addVertex(s, 0, &p, npol, pie_level_normals));
		indices.emplace_back(addVertex(s, 1, &p, npol, pie_level_normals));
		indices.emplace_back(addVertex(s, 2, &p, npol, pie_level_normals));
	}

	s.vertexCount = vertexCount;

	// Tangents are optional, only if normals were loaded and passed sanity check above
	if (!pie_level_normals.empty())
	{
		tangents.clear();
		tangents.resize(static_cast<size_t>(vertexCount) * 4, 0.f);

		const bool haveTangents = generateTangents();

		if (haveTangents && !tangents.empty())
		{
			if (!s.buffers[VBO_TANGENT])
				s.buffers[VBO_TANGENT] = gfx_api::context::get().create_buffer_object(gfx_api::buffer::usage::vertex_buffer, gfx_api::context::buffer_storage_hint::static_draw, "tangent buffer");
			s.buffers[VBO_TANGENT]->upload(tangents.size() * sizeof(gfx_api::gfxFloat), tangents.data());
		}
	}

	if (!s.buffers[VBO_VERTEX])
		s.buffers[VBO_VERTEX] = gfx_api::context::get().create_buffer_object(gfx_api::buffer::usage::vertex_buffer, gfx_api::context::buffer_storage_hint::static_draw, "vertex buffer");
	if (vertices.empty())
	{
		debug(LOG_ERROR, "_imd_load_level: file corrupt? - no vertices?: %s (key: %s)", filename.toUtf8().c_str(), key.c_str());
	}
	s.buffers[VBO_VERTEX]->upload(vertices.size() * sizeof(gfx_api::gfxFloat), vertices.data());

	if (!s.buffers[VBO_NORMAL])
		s.buffers[VBO_NORMAL] = gfx_api::context::get().create_buffer_object(gfx_api::buffer::usage::vertex_buffer, gfx_api::context::buffer_storage_hint::static_draw, "normals buffer");
	if (normals.empty())
	{
		debug(LOG_ERROR, "_imd_load_level: file corrupt? - no normals?: %s (key: %s)", filename.toUtf8().c_str(), key.c_str());
	}
	s.buffers[VBO_NORMAL]->upload(normals.size() * sizeof(gfx_api::gfxFloat), normals.data());

	if (!s.buffers[VBO_INDEX])
		s.buffers[VBO_INDEX] = gfx_api::context::get().create_buffer_object(gfx_api::buffer::usage::index_buffer, gfx_api::context::buffer_storage_hint::static_draw, "index buffer");
	if (indices.empty())
	{
		debug(LOG_ERROR, "_imd_load_level: file corrupt? - no indices?: %s (key: %s)", filename.toUtf8().c_str(), key.c_str());
	}
	s.buffers[VBO_INDEX]->upload(indices.size() * sizeof(uint16_t), indices.data());

	if (!s.buffers[VBO_TEXCOORD])
		s.buffers[VBO_TEXCOORD] = gfx_api::context::get().create_buffer_object(gfx_api::buffer::usage::vertex_buffer, gfx_api::context::buffer_storage_hint::static_draw, "tex coords buffer");
	if (texcoords.empty())
	{
		debug(LOG_ERROR, "_imd_load_level: file corrupt? - no texcoords?: %s (key: %s)", filename.toUtf8().c_str(), key.c_str());
	}
	s.buffers[VBO_TEXCOORD]->upload(texcoords.size() * sizeof(gfx_api::gfxFloat), texcoords.data());

	indices.resize(0);
	vertices.resize(0);
	texcoords.resize(0);
	normals.resize(0);
	tangents.resize(0);
}

/*!
 * Load shape levels recursively
 * \param ppFileData Pointer to the data (usually read from a file)
 * \param FileDataEnd ???
 * \param nlevels Number of levels to load
 * \return pointer to iFSDShape structure (or NULL on error)
 * \pre ppFileData loaded
 * \post s allocated
 */
static_assert(PATH_MAX >= 255, "PATH_MAX is insufficient!");
static std::unique_ptr<iIMDShape> _imd_load_level(const WzString &filename, const char **ppFileData, const char *FileDataEnd, int pieVersion, uint32_t level, const LevelSettings &globalLevelSettings, bool skipGPUData, bool skipDuplicateLoadChecks)
{
	const char *pFileData = *ppFileData;
	char buffer[PATH_MAX] = {'\0'}; uint32_t value = 0;
	int cnt = 0, scanResult = 0;

	// insert model
	std::string key = filename.toStdString();
	if (level > 0)
	{
		key += "_" + std::to_string(level);
	}
	if (!skipDuplicateLoadChecks)
	{
		ASSERT(models.count(key) == 0, "Duplicate model load for %s!", key.c_str());
	}
	auto pAllocatedShape = std::make_unique<iIMDShape>();
	iIMDShape &s = *pAllocatedShape;
	s.modelName = WzString::fromUtf8(key);
	s.modelLevel = level;
	s.pShadowPoints = &s.points;
	s.pShadowPolys = &s.polys;

	LevelSettings levelSettings;
	if (pieVersion >= PIE_VER_4)
	{
		// While level settings are supported at the global level, each level can also specify its own settings overrides (as of WZ 4.4+) which take precedence
		if (!_imd_load_level_settings(filename, &pFileData, FileDataEnd, pieVersion, false, levelSettings))
		{
			debug(LOG_ERROR, "%s: Failed to load level settings (level: %" PRIu32 ")", filename.toUtf8().c_str(), level);
			return nullptr;
		}
	}

	IMD_Line lineToProcess;
	lineToProcess.pNextLineBegin = pFileData;

	auto getNextPossibleIgnoredCommand = [&]() -> bool {
		pFileData = lineToProcess.pNextLineBegin;
		if (!imdGetNextLine(pFileData, FileDataEnd, lineToProcess))
		{
			// no more lines
			return false;
		}
		scanResult = sscanf(lineToProcess.lineContents.c_str(), "%255s %n", buffer, &cnt);
		if (scanResult != 1)
		{
			return false;
		}
		return true;
	};

	auto getNextPossibleCommandLine = [&]() -> bool {
		pFileData = lineToProcess.pNextLineBegin;
		if (!imdGetNextLine(pFileData, FileDataEnd, lineToProcess))
		{
			// no more lines
			return false;
		}
		scanResult = sscanf(lineToProcess.lineContents.c_str(), "%255s %" PRIu32 "%n", buffer, &value, &cnt);
		if (scanResult != 2)
		{
			return false;
		}
		return true;
	};

	getNextPossibleIgnoredCommand();
	ASSERT_OR_RETURN(nullptr, scanResult == 1, "Bad directive following LEVEL");

	// Optionally load and ignore deprecated MATERIALS directive
	if (strcmp(buffer, "MATERIALS") == 0)
	{
		debug(LOG_WARNING, "MATERIALS directive no longer supported!");
		if (!getNextPossibleIgnoredCommand())
		{
			debug(LOG_ERROR, "_imd_load_level(1a): file corrupt: %s", filename.toUtf8().c_str());
			return nullptr;
		}
	}
	if (strcmp(buffer, "SHADERS") == 0)
	{
		debug(LOG_WARNING, "SHADERS directive no longer supported!");
		if (!getNextPossibleIgnoredCommand())
		{
			debug(LOG_ERROR, "_imd_load_level(1b): file corrupt: %s", filename.toUtf8().c_str());
			return nullptr;
		}
	}

	lineToProcess.pNextLineBegin = pFileData; // re-process the directive
	if (!getNextPossibleCommandLine())
	{
		debug(LOG_ERROR, "_imd_load_level(2): file corrupt: %s", filename.toUtf8().c_str());
		return nullptr;
	}

	// load points
	ASSERT_OR_RETURN(nullptr, strcmp(buffer, "POINTS") == 0, "Expecting 'POINTS' directive, got: %s", buffer);
	uint32_t npoints = value;
	if (!_imd_load_points(&lineToProcess.pNextLineBegin, FileDataEnd, s, npoints))
	{
		debug(LOG_ERROR, "_imd_load_level(2a): file corrupt: %s", filename.toUtf8().c_str());
		return nullptr;
	}

	if (!getNextPossibleCommandLine())
	{
		debug(LOG_ERROR, "_imd_load_level(3): file corrupt: %s", filename.toUtf8().c_str());
		return nullptr;
	}

	uint32_t npolys = value;
	std::vector<Vector3f> pie_level_normals;

	// It could be optional normals directive
 	if (strcmp(buffer, "NORMALS") == 0)
 	{
		if (!_imd_load_normals(&lineToProcess.pNextLineBegin, FileDataEnd, pie_level_normals, npolys))
		{
			debug(LOG_ERROR, "_imd_load_level(3n): file corrupt - invalid normals: %s", filename.toUtf8().c_str());
			return nullptr;
		}

 		// Attemps to read polys again
		if (!getNextPossibleCommandLine())
		{
			debug(LOG_ERROR, "_imd_load_level(3a): file corrupt: %s", filename.toUtf8().c_str());
			return nullptr;
		}
		npolys = value;
		debug(LOG_3D, "imd[_load_level] = normals %d", static_cast<int>(pie_level_normals.size()));
 	}

	ASSERT_OR_RETURN(nullptr, strcmp(buffer, "POLYGONS") == 0, "Expecting 'POLYGONS' directive, got: %s", buffer);
	ASSERT_OR_RETURN(nullptr, npolys <= MAX_PIE_POLYGONS, "'POLYGONS' directive count (%" PRIu32") exceeds maximum supported (%" PRIu32")", npolys, MAX_PIE_POLYGONS);
	ASSERT_OR_RETURN(nullptr, pie_level_normals.empty() || pie_level_normals.size() == static_cast<size_t>(npolys) * 3, "'NORMALS' count (%zu) does not match 'POLYGONS' count (%" PRIu32") in %s", pie_level_normals.size() / 3, npolys, filename.toUtf8().c_str());
	s.polys.resize(npolys);

	if (!_imd_load_polys(filename, &lineToProcess.pNextLineBegin, FileDataEnd, &s, pieVersion, npoints))
	{
		debug(LOG_ERROR, "_imd_load_level(3b): file corrupt - invalid polys: %s", filename.toUtf8().c_str());
		return nullptr;
	}

	// optional stuff : levels, object animations, connectors, shadow points + polys
	s.objanimframes = 0;
	while (getNextPossibleCommandLine())
	{
		if (strcmp(buffer, "LEVEL") == 0)	// check for next level
		{
			debug(LOG_3D, "imd[_load_level] = npoints %" PRIu32 ", npolys %" PRIu32 "", npoints, npolys);
			// Quit this loop - parent will call _imd_load_level again to process another LEVEL section
			break;
		}
		else if (strcmp(buffer, "CONNECTORS") == 0)
		{
			//load connector stuff
			if (!_imd_load_connectors(&lineToProcess.pNextLineBegin, FileDataEnd, value, s))
			{
				debug(LOG_ERROR, "_imd_load_level(5): file corrupt - invalid shadowpoints: %s", filename.toUtf8().c_str());
				return nullptr;
			}
		}
		else if (strcmp(buffer, "ANIMOBJECT") == 0)
		{
			const char* pRestOfLine = lineToProcess.lineContents.c_str() + cnt;
			if (sscanf(pRestOfLine, "%d %d%n", &s.objanimcycles, &s.objanimframes, &cnt) != 2)
			{
				debug(LOG_ERROR, "%s bad ANIMOBJ: %s", filename.toUtf8().c_str(), pFileData);
				return nullptr;
			}
			// (0 frames is valid - the level isn't animated)
			if (s.objanimframes < 0 || s.objanimframes > MAX_PIE_ANIM_FRAMES || s.objanimcycles < 0
			    || value == 0 || value > static_cast<uint32_t>(std::numeric_limits<int>::max() / std::max({1, s.objanimframes, s.objanimcycles})))
			{
				debug(LOG_ERROR, "%s bad ANIMOBJ time / cycles / frames: %" PRIu32 " %d %d", filename.toUtf8().c_str(), value, s.objanimcycles, s.objanimframes);
				return nullptr;
			}
			s.objanimtime = static_cast<int>(value);
			pFileData = lineToProcess.pNextLineBegin;
			s.objanimdata.resize(s.objanimframes);
			for (int i = 0; i < s.objanimframes; i++)
			{
				if (!imdGetNextLine(pFileData, FileDataEnd, lineToProcess))
				{
					// no more lines
					debug(LOG_ERROR, "%s: Missing ANIMOBJECT frame line (EOF)", filename.toUtf8().c_str());
					return nullptr;
				}

				int frame = -1;
				Vector3i pos(0, 0, 0), rot(0, 0, 0);

				if (sscanf(lineToProcess.lineContents.c_str(), "%d %d %d %d %d %d %d %f %f %f%n",
				           &frame, &pos.x, &pos.y, &pos.z, &rot.x, &rot.y, &rot.z,
				           &s.objanimdata[i].scale.x, &s.objanimdata[i].scale.y, &s.objanimdata[i].scale.z, &cnt) != 10)
				{
					debug(LOG_ERROR, "%s: Invalid object animation level %" PRIu32 ", line %d, frame %d", filename.toUtf8().c_str(), level, i, frame);
				}
				ASSERT(frame == i, "%s: Invalid frame enumeration object animation (level %" PRIu32 ") %d: %d", filename.toUtf8().c_str(), level, i, frame);
				s.objanimdata[i].pos.x = static_cast<float>(pos.x) / static_cast<float>(INT_SCALE);
				s.objanimdata[i].pos.y = static_cast<float>(pos.z) / static_cast<float>(INT_SCALE);
				s.objanimdata[i].pos.z = static_cast<float>(pos.y) / static_cast<float>(INT_SCALE);
				s.objanimdata[i].rot.pitch = static_cast<uint16_t>(static_cast<int32_t>(-(rot.x * DEG_1 / INT_SCALE)));
				s.objanimdata[i].rot.direction = static_cast<uint16_t>(static_cast<int32_t>(-(rot.z * DEG_1 / INT_SCALE)));
				s.objanimdata[i].rot.roll = static_cast<uint16_t>(static_cast<int32_t>(-(rot.y * DEG_1 / INT_SCALE)));
				pFileData = lineToProcess.pNextLineBegin;
			}
		}
		else if (strcmp(buffer, "SHADOWPOINTS") == 0)
		{
			ASSERT_OR_RETURN(nullptr, value > 0, "Invalid 'SHADOW_POINTS' count, got: %" PRIu32, value);
			uint32_t nShadowPoints = value;

			iIMDShape tmpShadowShape;
			if (!_imd_load_points(&lineToProcess.pNextLineBegin, FileDataEnd, tmpShadowShape, nShadowPoints))
			{
				debug(LOG_ERROR, "_imd_load_level(7): file corrupt - invalid shadowpoints: %s", filename.toUtf8().c_str());
				return nullptr;
			}

			s.altShadowPoints = std::move(tmpShadowShape.points);
			s.altShadowPolys.clear(); // these index into altShadowPoints
		}
		else if (strcmp(buffer, "SHADOWPOLYGONS") == 0)
		{
			ASSERT_OR_RETURN(nullptr, s.altShadowPoints.size() > 0, "'SHADOW_POLYGONS' must follow a non-empty SHADOW_POINTS section");
			ASSERT_OR_RETURN(nullptr, value > 0, "Invalid 'SHADOW_POLYGONS' count, got: %" PRIu32, value);
			ASSERT_OR_RETURN(nullptr, value <= MAX_PIE_POLYGONS, "'SHADOW_POLYGONS' directive count (%" PRIu32") exceeds maximum supported (%d)", value, MAX_PIE_POLYGONS);
			uint32_t nShadowPolys = static_cast<uint32_t>(value);

			iIMDShape tmpShadowShape;
			tmpShadowShape.points = std::move(s.altShadowPoints);
			tmpShadowShape.polys.resize(nShadowPolys);
			if (!_imd_load_polys(filename, &lineToProcess.pNextLineBegin, FileDataEnd, &tmpShadowShape, PIE_FLOAT_VER, static_cast<uint32_t>(tmpShadowShape.points.size()), true))
			{
				debug(LOG_ERROR, "_imd_load_level(8): file corrupt - invalid shadowpolygons: %s", filename.toUtf8().c_str());
				return nullptr;
			}

			s.altShadowPoints = std::move(tmpShadowShape.points);
			s.altShadowPolys = std::move(tmpShadowShape.polys);
		}
		else
		{
			debug(LOG_ERROR, "(_load_level) unexpected directive %s %" PRIu32, buffer, value);
			break;
		}
	}

	// Sanity checks
 	if (!pie_level_normals.empty())
 	{
 		if (s.polys.size() * 3 != pie_level_normals.size())
 		{
 			debug(LOG_ERROR, "imd[_load_level] = got %" PRIu32 " npolys, but there are only %zu normals! Discarding normals...",
 			      npolys, pie_level_normals.size());
 			// This will force usage of calculated normals in addVertex
 			pie_level_normals.clear();
 		}
 	}
	if (!s.altShadowPoints.empty())
	{
		if (!s.altShadowPolys.empty())
		{
			s.pShadowPoints = &s.altShadowPoints;
			s.pShadowPolys = &s.altShadowPolys;
		}
		else
		{
			debug(LOG_ERROR, "imd[_load_level] = %zu SHADOWPOINTS specified, but there are no SHADOWPOLYGONS! Discarding shadow points...",
				  s.altShadowPoints.size());
			s.altShadowPoints.clear();
			s.altShadowPolys.clear();
		}
	}
	else
	{
		s.altShadowPoints.clear();
		s.altShadowPolys.clear();
	}

	s.cornerNormals = pie_level_normals;

	// FINALLY, massage the data into what can stream directly to GPU buffers
	if (!skipGPUData)
	{
		uploadLevelBuffers(s, pie_level_normals, filename, key);
	}

	*ppFileData = pFileData;

	// decide which flags to use (local level override or global)
	unsigned int flags = (levelSettings.imd_flags.has_value() ? levelSettings.imd_flags.value() : globalLevelSettings.imd_flags.value_or(0));
	s.flags = flags;

	// default for interpolation is on
	s.interpolate = (levelSettings.interpolate.has_value() ? levelSettings.interpolate.value() : globalLevelSettings.interpolate.value_or(true));

	_imd_determine_tileset_texture_files(s, globalLevelSettings, levelSettings);

	return pAllocatedShape;
}

/// Gives a model made from part of `source` its textures and flags, then its bounds and GPU buffers,
/// with tangents if it has corner normals
static void finishModelPart(iIMDShape &part, const iIMDShape &source, bool normalMap)
{
	part.flags = source.flags;
	part.interpolate = source.interpolate;
	part.modelName = source.modelName;
	part.modelLevel = source.modelLevel;
	part.tilesetTextureFiles = source.tilesetTextureFiles;
	if (!normalMap)
	{
		for (TilesetTextureFiles &files : part.tilesetTextureFiles)
		{
			files.normalfile.clear();
		}
	}
	_imd_calc_bounds(part);

	ASSERT(part.cornerNormals.empty() || part.cornerNormals.size() == part.polys.size() * 3, "%zu corner normals for %zu polygons", part.cornerNormals.size(), part.polys.size());
	if (part.cornerNormals.size() != part.polys.size() * 3)
	{
		part.cornerNormals.clear();
	}
	uploadLevelBuffers(part, part.cornerNormals, source.modelName, "part");
}

std::unique_ptr<iIMDShape> iV_DisplayModelPart(const iIMDShape &source, const std::vector<uint32_t> &polys, bool doubleSided)
{
	auto part = std::make_unique<iIMDShape>();
	std::vector<int64_t> remap(source.points.size(), -1);
	for (uint32_t polyIdx : polys)
	{
		ASSERT_OR_RETURN(nullptr, polyIdx < source.polys.size(), "Invalid polygon %" PRIu32 " of %zu", polyIdx, source.polys.size());
		iIMDPoly poly = source.polys[polyIdx];
		for (uint32_t &index : poly.pindex)
		{
			ASSERT_OR_RETURN(nullptr, index < source.points.size(), "Invalid point %" PRIu32 " of %zu", index, source.points.size());
			if (remap[index] < 0)
			{
				remap[index] = static_cast<int64_t>(part->points.size());
				part->points.push_back(source.points[index]);
			}
			index = static_cast<uint32_t>(remap[index]);
		}
		part->polys.push_back(poly);
		if (source.cornerNormals.size() == source.polys.size() * 3)
		{
			part->cornerNormals.insert(part->cornerNormals.end(), source.cornerNormals.begin() + polyIdx * 3, source.cornerNormals.begin() + polyIdx * 3 + 3);
		}
	}
	ASSERT_OR_RETURN(nullptr, !part->polys.empty() && part->polys.size() * (doubleSided ? 2 : 1) <= MAX_PIE_POLYGONS, "Invalid polygon count %zu", part->polys.size());

	// Shadows keep one side
	part->altShadowPoints = part->points;
	part->altShadowPolys = part->polys;
	part->pShadowPoints = &part->altShadowPoints;
	part->pShadowPolys = &part->altShadowPolys;
	if (doubleSided)
	{
		const size_t singleSided = part->polys.size();
		for (size_t i = 0; i < singleSided; ++i)
		{
			iIMDPoly back = part->polys[i];
			std::swap(back.pindex[1], back.pindex[2]);
			std::swap(back.texCoord[1], back.texCoord[2]);
			back.normal = -back.normal;
			part->polys.push_back(back);
			if (!part->cornerNormals.empty())
			{
				const Vector3f *front = &part->cornerNormals[i * 3];
				const Vector3f reversed[3] = {-front[0], -front[2], -front[1]};
				part->cornerNormals.insert(part->cornerNormals.end(), reversed, reversed + 3);
			}
		}
	}

	finishModelPart(*part, source, true);
	return part;
}

std::unique_ptr<iIMDShape> iV_DisplayModelFromPolys(const iIMDShape &source, std::vector<Vector3f> points, std::vector<iIMDPoly> polys, std::vector<Vector3f> cornerNormals, bool normalMap)
{
	ASSERT_OR_RETURN(nullptr, !polys.empty() && polys.size() <= MAX_PIE_POLYGONS, "Invalid polygon count %zu", polys.size());
	for (const iIMDPoly &poly : polys)
	{
		for (uint32_t index : poly.pindex)
		{
			ASSERT_OR_RETURN(nullptr, index < points.size(), "Invalid point %" PRIu32 " of %zu", index, points.size());
		}
	}
	auto part = std::make_unique<iIMDShape>();
	part->points = std::move(points);
	part->polys = std::move(polys);
	part->pShadowPoints = &part->points;
	part->pShadowPolys = &part->polys;
	part->cornerNormals = std::move(cornerNormals);
	finishModelPart(*part, source, normalMap);
	return part;
}

/*!
 * Load ppFileData into a shape
 * \param ppFileData Data from the IMD file
 * \param FileDataEnd Endpointer
 * \return The shape, constructed from the data read
 */
// ppFileData is incremented to the end of the file on exit!
static std::unique_ptr<iIMDShape> iV_ProcessIMD(const WzString &filename, const char **ppFileData, const char *FileDataEnd, bool skipGPUData, bool skipDuplicateLoadChecks)
{
	const char *pFileData = *ppFileData;
	char buffer[PATH_MAX] = {};
	int cnt = 0;
	unsigned value = 0;
	unsigned nlevels = 0;
	int32_t imd_version;
	iIMDBaseShape *objanimpie[ANIM_EVENT_COUNT];

	IMD_Line lineToProcess;
	if (!imdGetNextLine(pFileData, FileDataEnd, lineToProcess) || sscanf(lineToProcess.lineContents.c_str(), "%255s %d", buffer, &imd_version) != 2)
	{
		debug(LOG_ERROR, "%s: bad PIE version: (%s)", filename.toUtf8().c_str(), buffer);
		++modelLoadingErrors;
		assert(false);
		return nullptr;
	}
	pFileData = lineToProcess.pNextLineBegin;

	if (strcmp(PIE_NAME, buffer) != 0)
	{
		debug(LOG_ERROR, "%s: Not an IMD file (%s %d)", filename.toUtf8().c_str(), buffer, imd_version);
		++modelLoadingErrors;
		return nullptr;
	}

	//Now supporting version PIE_VER and PIE_FLOAT_VER files
	if (imd_version < PIE_MIN_VER || imd_version > PIE_MAX_VER)
	{
		debug(LOG_ERROR, "%s: Version %d not supported", filename.toUtf8().c_str(), imd_version);
		++modelLoadingErrors;
		return nullptr;
	}

	LevelSettings globalLevelSettings;
	if (!_imd_load_level_settings(filename, &pFileData, FileDataEnd, imd_version, true, globalLevelSettings))
	{
		debug(LOG_ERROR, "%s: Failed to load level settings", filename.toUtf8().c_str());
		++modelLoadingErrors;
		return nullptr;
	}
	// TYPE is required in the global scope
	ASSERT_OR_RETURN(nullptr, globalLevelSettings.imd_flags.has_value(), "%s: Missing TYPE line", filename.toUtf8().c_str());

	auto getNextPossibleCommandLine = [&]() -> bool {
		pFileData = lineToProcess.pNextLineBegin;
		if (!imdGetNextLine(pFileData, FileDataEnd, lineToProcess))
		{
			// no more lines
			return false;
		}
		auto scanResult = sscanf(lineToProcess.lineContents.c_str(), "%255s %u%n", buffer, &value, &cnt);
		if (scanResult != 2)
		{
			return false;
		}
		return true;
	};

	lineToProcess.pNextLineBegin = pFileData;

	/* Next: either EVENT or LEVELS */
	if (!getNextPossibleCommandLine())
	{
		debug(LOG_ERROR, "%s: Expecting EVENT or LEVELS: %s", filename.toUtf8().c_str(), buffer);
		++modelLoadingErrors;
		return nullptr;
	}

	for (int i = 0; i < ANIM_EVENT_COUNT; i++)
	{
		objanimpie[i] = nullptr;
	}
	while (strncmp(buffer, "EVENT", 5) == 0)
	{
		char animpie[PATH_MAX];

		if (value >= ANIM_EVENT_COUNT)
		{
			debug(LOG_ERROR, "%s: Invalid event type %u", filename.toUtf8().c_str(), value);
			++modelLoadingErrors;
			return nullptr;
		}
		const char* pRestOfLine = lineToProcess.lineContents.c_str() + cnt;
		if (sscanf(pRestOfLine, "%255s%n", animpie, &cnt) != 1)
		{
			debug(LOG_ERROR, "%s animation model corrupt: %s", filename.toUtf8().c_str(), buffer);
			++modelLoadingErrors;
			return nullptr;
		}

		objanimpie[value] = modelGet(animpie);

		/* Try -yet again- to read in LEVELS directive */
		if (!getNextPossibleCommandLine())
		{
			debug(LOG_ERROR, "%s: Bad levels info: %s", filename.toUtf8().c_str(), buffer);
			++modelLoadingErrors;
			return nullptr;
		}
	}

	if (strncmp(buffer, "LEVELS", 6) != 0)
	{
		debug(LOG_ERROR, "%s: Expecting 'LEVELS' directive (%s)", filename.toUtf8().c_str(), buffer);
		++modelLoadingErrors;
		return nullptr;
	}
	nlevels = value;

	std::unique_ptr<iIMDShape> firstLevel = nullptr;
	iIMDShape *lastLevel = nullptr;
	for (uint32_t level = 0; level < nlevels; ++level)
	{
		/* Read LEVEL directive */
		if (!getNextPossibleCommandLine())
		{
			debug(LOG_ERROR, "(_load_level) file corrupt -J");
			++modelLoadingErrors;
			return nullptr;
		}
		if (strncmp(buffer, "LEVEL", 5) != 0)
		{
			debug(LOG_ERROR, "%s: Expecting 'LEVEL' directive (%s)", filename.toUtf8().c_str(), buffer);
			++modelLoadingErrors;
			return nullptr;
		}
		if (value != (level + 1))
		{
			debug(LOG_ERROR, "%s: LEVEL %" PRIu32 " is invalid - expecting LEVEL %" PRIu32 " (LEVELS must be sequential, starting at 1)", filename.toUtf8().c_str(), value, level);
			++modelLoadingErrors;
			return nullptr;
		}

		std::unique_ptr<iIMDShape> shape = _imd_load_level(filename, &lineToProcess.pNextLineBegin, FileDataEnd, imd_version, level, globalLevelSettings, skipGPUData, skipDuplicateLoadChecks);
		if (shape == nullptr)
		{
			debug(LOG_ERROR, "%s: Unsuccessful loading level %" PRIu32, filename.toUtf8().c_str(), (level + 1));
			++modelLoadingErrors;
			return nullptr;
		}

		if (lastLevel)
		{
			lastLevel->next = std::move(shape);
			lastLevel = lastLevel->next.get();
		}
		else
		{
			ASSERT(level == 0, "Invalid level");
			firstLevel = std::move(shape);
			lastLevel = firstLevel.get();
		}

		pFileData = lineToProcess.pNextLineBegin;
	}

	ASSERT_OR_RETURN(nullptr, firstLevel != nullptr, "%s: Has no levels?", filename.toUtf8().c_str());

	// copy over model-wide animation information, stored only in the first level
	for (int i = 0; i < ANIM_EVENT_COUNT; i++)
	{
		firstLevel->objanimpie[i] = objanimpie[i];
	}

	// TODO: once all levels have been loaded, re-calculate the bounds of the first level using all the levels' points?

	*ppFileData = pFileData;
	return firstLevel;
}
