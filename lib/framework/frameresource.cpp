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
/*
 * FrameResource.c
 *
 * Framework Resource file processing functions
 *
 */
#include "frameresource.h"

#include "resource_loading_controller.h"

#include "string_ext.h"
#include "physfs_ext.h"
#include "object_list_iteration.h"

#include "file.h"
#include "resly.h"

#include <list>
#include <algorithm>

// Local prototypes
static std::list<RES_TYPE *> psResTypes;

/* The initial resource directory and the current resource directory */
char aResDir[PATH_MAX];
char aCurrResDir[PATH_MAX];

// the current resource block ID
static SDWORD resBlockID;

// prototypes
static void ResetResourceFile();

static ResLoadPlan *activeResLoadPlan = nullptr;
static size_t resLoadPlanEntriesPerStepSetting = 1;

bool resParserBeginLoadPlanBuild(ResLoadPlan *plan)
{
	ASSERT(plan != nullptr, "resParserBeginLoadPlanBuild called with null plan");
	ASSERT(activeResLoadPlan == nullptr, "res parser plan build already active");
	if (plan == nullptr || activeResLoadPlan != nullptr)
	{
		return false;
	}

	activeResLoadPlan = plan;
	activeResLoadPlan->entries.clear();
	activeResLoadPlan->nextEntry = 0;
	sstrcpy(aCurrResDir, aResDir);
	return true;
}

void resParserEndLoadPlanBuild()
{
	activeResLoadPlan = nullptr;
}

bool resParserSetDirectory(const char *directory)
{
	size_t len;

	ASSERT(activeResLoadPlan != nullptr, "resParserSetDirectory called without an active plan");
	ASSERT(directory != nullptr, "resParserSetDirectory called with null directory");
	if (activeResLoadPlan == nullptr || directory == nullptr)
	{
		return false;
	}

	debug(LOG_NEVER, "directory: %s", directory);
	const size_t baseLength = (strncmp(directory, "/:", strlen("/:")) == 0) ? 0 : strlen(aResDir);
	if (baseLength + strlen(directory) + 2 > sizeof(aCurrResDir))
	{
		debug(LOG_ERROR, "Resource directory name too long: %s", directory);
		return false;
	}
	if (strncmp(directory, "/:", strlen("/:")) == 0)
	{
		sstrcpy(aCurrResDir, directory);
	}
	else
	{
		sstrcpy(aCurrResDir, aResDir);
		sstrcat(aCurrResDir, directory);
	}

	if (strlen(directory) > 0)
	{
		ASSERT(WZ_PHYSFS_isDirectory(aCurrResDir), "%s is not a directory!", aCurrResDir);
		if (!WZ_PHYSFS_isDirectory(aCurrResDir))
		{
			debug(LOG_ERROR, "Resource directory does not exist: %s", aCurrResDir);
			return false;
		}

		len = strlen(aCurrResDir);
		aCurrResDir[len] = '/';
		aCurrResDir[len + 1] = 0;
		debug(LOG_NEVER, "Current resource directory: %s", aCurrResDir);
	}

	return true;
}

bool resParserAddFile(const char *type, const char *file)
{
	ASSERT(activeResLoadPlan != nullptr, "resParserAddFile called without an active plan");
	ASSERT(type != nullptr, "resParserAddFile called with null type");
	ASSERT(file != nullptr, "resParserAddFile called with null file");
	if (activeResLoadPlan == nullptr || type == nullptr || file == nullptr)
	{
		return false;
	}

	debug(LOG_NEVER, "file: %s %s", type, file);
	activeResLoadPlan->entries.push_back({aCurrResDir, type, file});
	return true;
}


/* next four used in HashPJW */
#define	BITS_IN_int		32
#define	THREE_QUARTERS	((UDWORD) ((BITS_IN_int * 3) / 4))
#define	ONE_EIGHTH		((UDWORD) (BITS_IN_int / 8))
#define	HIGH_BITS		( ~((UDWORD)(~0) >> ONE_EIGHTH ))

/***************************************************************************/
/*
 * HashString
 *
 * Adaptation of Peter Weinberger's (PJW) generic hashing algorithm listed
 * in Binstock+Rex, "Practical Algorithms" p 69.
 *
 * Accepts string and returns hashed integer.
 */
/***************************************************************************/
static UDWORD HashString(const char *c)
{
	UDWORD	iHashValue;

	assert(c != nullptr);
	assert(*c != 0x0);

	for (iHashValue = 0; *c; ++c)
	{
		unsigned int i;
		iHashValue = (iHashValue << ONE_EIGHTH) + *c;

		i = iHashValue & HIGH_BITS;
		if (i != 0)
		{
			iHashValue = (iHashValue ^ (i >> THREE_QUARTERS)) &
			             ~HIGH_BITS;
		}
	}
	return iHashValue;
}

/* Converts lower case ASCII characters into upper case characters
 * \param c the character to convert
 * \return an upper case ASCII character
 */
static inline char upcaseASCII(char c)
{
	// If this is _not_ a lower case character simply return
	if (c < 'a' || c > 'z')
	{
		return c;
	}
	// Otherwise substract 32 to make the lower case character an upper case one
	else
	{
		return c - 32;
	}
}

static UDWORD HashStringIgnoreCase(const char *c)
{
	UDWORD	iHashValue;

	assert(c != nullptr);
	assert(*c != 0x0);

	for (iHashValue = 0; *c; ++c)
	{
		unsigned int i;
		iHashValue = (iHashValue << ONE_EIGHTH) + upcaseASCII(*c);

		i = iHashValue & HIGH_BITS;
		if (i != 0)
		{
			iHashValue = (iHashValue ^ (i >> THREE_QUARTERS)) &
			             ~HIGH_BITS;
		}
	}
	return iHashValue;
}

/* Initialise the resource module */
bool resInitialise()
{
	ASSERT(psResTypes.empty(),
	       "resInitialise: resource module hasn't been shut down??");
	psResTypes.clear();
	resBlockID = 0;
	activeResLoadPlan = nullptr;
	resLoadPlanEntriesPerStepSetting = 1;

	ResetResourceFile();

	return true;
}


/* Shutdown the resource module */
void resShutDown()
{
	if (!psResTypes.empty())
	{
		debug(LOG_WZ, "resShutDown: warning resources still allocated");
		resReleaseAll();
	}
}

// force set the base resource directory
void resForceBaseDir(const char *pResDir)
{
	sstrcpy(aResDir, pResDir);
	sstrcpy(aCurrResDir, pResDir);
}

// set the base resource directory
void resSetBaseDir(const char *pResDir)
{
	sstrcpy(aResDir, pResDir);
}

namespace
{

bool resPrepareLoadPlan(const char *pResFile, SDWORD blockID, ResLoadPlan &plan)
{
	bool retval = true;
	lexerinput_t input;

	sstrcpy(aCurrResDir, aResDir);

	// Note the block id number
	resBlockID = blockID;

	debug(LOG_WZ, "resLoad: loading [directory: %s] %s", WZ_PHYSFS_getRealDir_String(pResFile).c_str(), pResFile);

	// Load the RES file; allocate memory for a wrf, and load it
	input.type = LEXINPUT_PHYSFS;
	input.input.physfsfile = openLoadFile(pResFile, true);
	if (!input.input.physfsfile)
	{
		debug(LOG_FATAL, "Could not open file %s", pResFile);
		return false;
	}

	plan = {};
	plan.resourceFile = pResFile;
	plan.blockID = blockID;
	if (!resParserBeginLoadPlanBuild(&plan))
	{
		PHYSFS_close(input.input.physfsfile);
		return false;
	}

	res_set_extra(&input);

	// Parse the RES file
	if (res_parse() != 0)
	{
		debug(LOG_FATAL, "Failed to parse %s", pResFile);
		retval = false;
	}

	resParserEndLoadPlanBuild();
	res_lex_destroy();
	PHYSFS_close(input.input.physfsfile);

	return retval;
}

bool resLoadPlanStep(ResLoadPlan &plan, size_t maxEntriesPerStep)
{
	resBlockID = plan.blockID;
	for (size_t processed = 0; processed < maxEntriesPerStep && plan.nextEntry < plan.entries.size(); ++processed, ++plan.nextEntry)
	{
		const ResLoadPlanEntry &entry = plan.entries[plan.nextEntry];
		sstrcpy(aCurrResDir, entry.resourceDirectory.c_str());
		if (!resLoadFile(entry.type.c_str(), entry.file.c_str()))
		{
			return false;
		}
	}

	return true;
}

bool resLoadPlanComplete(const ResLoadPlan &plan)
{
	return plan.nextEntry >= plan.entries.size();
}

size_t resGetLoadPlanEntriesPerStep()
{
	return resLoadPlanEntriesPerStepSetting;
}

} // anonymous namespace

/* Parse the res file */
LoadingTask<> resLoad(ResourceLoadingController& controller, const char *pResFile, SDWORD blockID)
{
	ResLoadPlan plan;
	if (!resPrepareLoadPlan(pResFile, blockID, plan))
	{
		co_return load_fail();
	}

	co_await controller.yieldFrame();

	while (!resLoadPlanComplete(plan))
	{
		if (!resLoadPlanStep(plan, resGetLoadPlanEntriesPerStep()))
		{
			co_return load_fail();
		}
		co_await controller.yieldFrame();
	}

	co_return load_ok();
}

/* Allocate a RES_TYPE structure */
static RES_TYPE *resAlloc(const char *pType)
{
#ifdef DEBUG
	// Check for a duplicate type
	for (RES_TYPE* psT : psResTypes)
	{
		ASSERT(strcmp(psT->aType, pType) != 0, "Duplicate function for type: %s", pType);
	}
#endif

	// setup the structure
	auto psT = new RES_TYPE();
	sstrcpy(psT->aType, pType);
	psT->HashedType = HashString(psT->aType); // store a hased version for super speed !

	return psT;
}


/* Add a buffer load function for a file type */
bool resAddBufferLoad(const char *pType, RES_BUFFERLOAD buffLoad, RES_FREE release)
{
	RES_TYPE	*psT = resAlloc(pType);

	psT->buffLoad = buffLoad;
	psT->fileLoad = nullptr;
	psT->release = release;

	psResTypes.emplace_front(psT);

	return true;
}


/* Add a file name load function for a file type */
bool resAddFileLoad(const char *pType, RES_FILELOAD fileLoad, RES_FREE release)
{
	RES_TYPE	*psT = resAlloc(pType);

	psT->buffLoad = nullptr;
	psT->fileLoad = fileLoad;
	psT->release = release;

	psResTypes.emplace_front(psT);

	return true;
}

// Make a string lower case
void resToLower(char *pStr)
{
	while (*pStr != 0)
	{
		if (isupper(static_cast<unsigned char>(*pStr)))
		{
			*pStr = (char)(*pStr - (char)('A' - 'a'));
		}
		pStr += 1;
	}
}


static char LastResourceFilename[PATH_MAX];

/*!
 * Returns the filename of the last resource file loaded
 * The filename is always null terminated
 */
const char *GetLastResourceFilename()
{
	return LastResourceFilename;
}

/*!
 * Set the resource name of the last resource file loaded
 */
void SetLastResourceFilename(const char *pName)
{
	sstrcpy(LastResourceFilename, pName);
}


// Structure for each file currently in use in the resource  ... probably only going to be one ... but we will handle upto MAXLOADEDRESOURCE
struct RESOURCEFILE
{
	char *pBuffer;	// a pointer to the data
	UDWORD size;	// number of bytes
	UBYTE	type;	// what type of resource is it
};

#define RESFILETYPE_EMPTY (0)			// empty entry
#define RESFILETYPE_LOADED (2)			// Loaded from a file (!)


#define MAXLOADEDRESOURCES (6)
static RESOURCEFILE LoadedResourceFiles[MAXLOADEDRESOURCES];



// Clear out the resource list ... needs to be called during init.
static void ResetResourceFile()
{
	UWORD i;

	for (i = 0; i < MAXLOADEDRESOURCES; i++)
	{
		LoadedResourceFiles[i].type = RESFILETYPE_EMPTY;
	}
}

// Returns an empty resource entry or -1 if none exsist
static SDWORD FindEmptyResourceFile()
{
	UWORD i;
	for (i = 0; i < MAXLOADEDRESOURCES ; i++)
	{
		if (LoadedResourceFiles[i].type == RESFILETYPE_EMPTY)
		{
			return (i);
		}

	}
	return (-1);			// ERROR
}


// Get a resource data file ... either loads it or just returns a pointer
static bool RetreiveResourceFile(char *ResourceName, RESOURCEFILE **NewResource)
{
	SDWORD ResID;
	RESOURCEFILE *ResData;
	UDWORD size;
	char *pBuffer;

	ResID = FindEmptyResourceFile();
	if (ResID == -1)
	{
		return (false);    // all resource files are full
	}

	ResData = &LoadedResourceFiles[ResID];
	*NewResource = ResData;

	// This is needed for files that do not fit in the WDG cache ... (VAB file for example)
	if (!loadFile(ResourceName, &pBuffer, &size))
	{
		return false;
	}

	ResData->type = RESFILETYPE_LOADED;
	ResData->size = size;
	ResData->pBuffer = pBuffer;
	return (true);
}


// Free up the file depending on what type it is
static void FreeResourceFile(RESOURCEFILE *OldResource)
{
	switch (OldResource->type)
	{
	case RESFILETYPE_LOADED:
		free(OldResource->pBuffer);
		OldResource->pBuffer = nullptr;
		break;

	default:
		debug(LOG_WARNING, "resource not freed");
	}


	// Remove from the list
	OldResource->type = RESFILETYPE_EMPTY;
}


static inline RES_DATA *resDataInit(const char *DebugName, UDWORD DataIDHash, void *pData, UDWORD BlockID)
{
	char *resID;

	// Allocate memory to hold the RES_DATA structure plus the identifying string
	RES_DATA *psRes = (RES_DATA *)malloc(sizeof(RES_DATA) + strlen(DebugName) + 1);
	if (!psRes)
	{
		debug(LOG_ERROR, "resDataInit: Out of memory");
		return nullptr;
	}

	// Initialize the pointer for our ID string
	resID = (char *)(psRes + 1);

	// Copy over the identifying string
	strcpy(resID, DebugName);
	psRes->aID = resID;

	psRes->pData = pData;
	psRes->blockID = BlockID;
	psRes->HashedID = DataIDHash;

	psRes->usage = 0;

	return psRes;
}


/*!
 * check if given file exists in a locale dependent subdir
 * if so, modify given fileName to hold the locale dep. file,
 * else do not change given fileName
 * \param[in,out] fileName must be at least PATH_MAX bytes large
 * \param maxlen indicates the maximum buffer size of \c fileName
 */
static void makeLocaleFile(char *fileName, size_t maxlen)  // given string must have PATH_MAX size
{
#ifdef ENABLE_NLS
	const char *language = getLanguage();
	char localeFile[PATH_MAX];

	if (language[0] == '\0' ||  // could not get language
	    strlen(fileName) + strlen(language) + 1 >= PATH_MAX)
	{
		return;
	}

	snprintf(localeFile, sizeof(localeFile), "locale/%s/%s", language, fileName);

	if (PHYSFS_exists(localeFile))
	{
		strlcpy(fileName, localeFile, maxlen);
		debug(LOG_WZ, "Found translated file: %s", fileName);
	}
#endif // ENABLE_NLS

	return;
}


/*!
 * Call the load function (registered in data.c)
 * for this filetype
 */
bool resLoadFile(const char *pType, const char *pFile)
{
	void		*pData = nullptr;
	char		aFileName[PATH_MAX];
	UDWORD HashedName, HashedType = HashString(pType);

	// Find the resource-type
	auto resTypeIt = std::find_if(psResTypes.begin(), psResTypes.end(), [pType, HashedType](const RES_TYPE* psT)
	{
		if (psT->HashedType == HashedType)
		{
			ASSERT(strcmp(psT->aType, pType) == 0, "Hash collision \"%s\" vs \"%s\"", psT->aType, pType);
			return true;
		}
		return false;
	});

	if (resTypeIt == psResTypes.end())
	{
		debug(LOG_WZ, "resLoadFile: Unknown type: %s", pType);
		return false;
	}
	RES_TYPE* psT = *resTypeIt;

	// Check for duplicates
	HashedName = HashStringIgnoreCase(pFile);
	for (const RES_DATA* psRes : psT->psRes)
	{
		if (psRes->HashedID == HashedName)
		{
			ASSERT(strcasecmp(psRes->aID, pFile) == 0, "Hash collision \"%s\" vs \"%s\"", psRes->aID, pFile);
			debug(LOG_WZ, "Duplicate file name: %s (hash %x) for type %s",
			      pFile, HashedName, psT->aType);
			// assume that they are actually both the same and silently fail
			// lovely little hack to allow some files to be loaded from disk (believe it or not!).
			return true;
		}
	}

	// Create the file name
	if (strlen(aCurrResDir) + strlen(pFile) + 1 >= PATH_MAX)
	{
		debug(LOG_ERROR, "resLoadFile: Filename too long!! %s%s", aCurrResDir, pFile);
		return false;
	}
	sstrcpy(aFileName, aCurrResDir);
	sstrcat(aFileName, pFile);

	makeLocaleFile(aFileName, sizeof(aFileName));  // check for translated file

	SetLastResourceFilename(pFile); // Save the filename in case any routines need it

	// load the resource
	if (psT->buffLoad)
	{
		RESOURCEFILE *Resource;

		// Load the file in a buffer
		if (!RetreiveResourceFile(aFileName, &Resource))
		{
			debug(LOG_ERROR, "resLoadFile: Unable to retrieve resource - %s", aFileName);
			return false;
		}

		// Now process the buffer data
		if (!psT->buffLoad(Resource->pBuffer, Resource->size, &pData))
		{
			ASSERT(false, "The load function for resource type \"%s\" failed for file \"%s\"", pType, pFile);
			FreeResourceFile(Resource);
			if (psT->release != nullptr)
			{
				psT->release(pData);
			}
			return false;
		}

		FreeResourceFile(Resource);
	}
	else if (psT->fileLoad)
	{
		// Process data directly from file
		if (!psT->fileLoad(aFileName, &pData))
		{
			ASSERT(false, "The load function for resource type \"%s\" failed for file \"%s\"", pType, pFile);
			if (psT->release != nullptr)
			{
				psT->release(pData);
			}
			return false;
		}
	}

	// Set up the resource structure if there is something to store
	if (pData != nullptr)
	{
		// LastResourceFilename may have been changed (e.g. by TEXPAGE loading)
		RES_DATA* psRes = resDataInit(GetLastResourceFilename(), HashStringIgnoreCase(GetLastResourceFilename()), pData, resBlockID);
		if (!psRes)
		{
			if (psT->release != nullptr)
			{
				psT->release(pData);
			}
			return false;
		}

		// Add the resource to the list
		psT->psRes.emplace_front(psRes);
	}
	return true;
}

/* Return the resource for a type and hashedname */
void *resGetDataFromHash(const char *pType, UDWORD HashedID)
{
	// Find the correct type
	UDWORD HashedType = HashString(pType);

	auto resTypeIt = std::find_if(psResTypes.begin(), psResTypes.end(), [HashedType](const RES_TYPE* psT)
	{
		return psT->HashedType == HashedType;
	});
	ASSERT(resTypeIt != psResTypes.end(), "resGetDataFromHash: Unknown type: %s", pType);
	if (resTypeIt == psResTypes.end())
	{
		return nullptr;
	}
	RES_TYPE* psT = *resTypeIt;

	auto res = std::find_if(psT->psRes.begin(), psT->psRes.end(), [HashedID](const RES_DATA* rd)
	{
		return rd->HashedID == HashedID;
	});

	ASSERT(res != psT->psRes.end(), "resGetDataFromHash: Unknown ID: %0x Type: %s", HashedID, pType);
	if (res == psT->psRes.end())
	{
		return nullptr;
	}

	(*res)->usage += 1;

	return (*res)->pData;
}


/* Return the resource for a type and ID */
void *resGetData(const char *pType, const char *pID)
{
	void *data = resGetDataFromHash(pType, HashStringIgnoreCase(pID));
	ASSERT(data != nullptr, "resGetData: Unable to find data for %s type %s", pID, pType);
	return data;
}


bool resGetHashfromData(const char *pType, const void *pData, UDWORD *pHash)
{
	// Find the correct type
	UDWORD	HashedType = HashString(pType);

	auto resTypeIt = std::find_if(psResTypes.begin(), psResTypes.end(), [HashedType](const RES_TYPE* psT)
	{
		return psT->HashedType == HashedType;
	});
	ASSERT_OR_RETURN(false, resTypeIt != psResTypes.end(), "Unknown type: %x", HashedType);
	RES_TYPE* psT = *resTypeIt;

	// Find the resource
	auto res = std::find_if(psT->psRes.begin(), psT->psRes.end(), [pData](const RES_DATA* rd)
	{
		return rd->pData == pData;
	});

	if (res == psT->psRes.end())
	{
		ASSERT(false, "resGetHashfromData:: couldn't find data for type %x\n", HashedType);
		return false;
	}

	*pHash = (*res)->HashedID;

	return true;
}

const char *resGetNamefromData(const char *type, const void *data)
{
	UDWORD   HashedType;

	if (type == nullptr || data == nullptr)
	{
		return "";
	}

	// Find the correct type
	HashedType = HashString(type);

	// Find the resource table for the given type
	auto resTypeIt = std::find_if(psResTypes.begin(), psResTypes.end(), [HashedType](const RES_TYPE* psT)
	{
		return psT->HashedType == HashedType;
	});
	if (resTypeIt == psResTypes.end())
	{
		ASSERT(false, "resGetHashfromData: Unknown type: %x", HashedType);
		return "";
	}
	RES_TYPE* psT = *resTypeIt;

	// Find the resource in the resource table
	auto res = std::find_if(psT->psRes.begin(), psT->psRes.end(), [data](const RES_DATA* rd)
	{
		return rd->pData == data;
	});

	if (res == psT->psRes.end())
	{
		ASSERT(false, "resGetHashfromData:: couldn't find data for type %x\n", HashedType);
		return "";
	}

	return (*res)->aID;
}

/* Simply returns true if a resource is present */
bool resPresent(const char *pType, const char *pID)
{
	// Find the correct type
	UDWORD HashedType = HashString(pType);

	auto resTypeIt = std::find_if(psResTypes.begin(), psResTypes.end(), [HashedType](const RES_TYPE* psT)
	{
		return psT->HashedType == HashedType;
	});
	/* Bow out if unrecognised type */
	ASSERT(resTypeIt != psResTypes.end(), "resPresent: Unknown type");
	if (resTypeIt == psResTypes.end())
	{
		return false;
	}
	RES_TYPE* psT = *resTypeIt;

	UDWORD HashedID = HashStringIgnoreCase(pID);
	auto res = std::find_if(psT->psRes.begin(), psT->psRes.end(), [HashedID](const RES_DATA* rd)
	{
		return rd->HashedID == HashedID;
	});
	return res != psT->psRes.end();
}


/* Release all the resources currently loaded and the resource load functions */
void resReleaseAll()
{
	resReleaseAllData();

	for (RES_TYPE* psT : psResTypes)
	{
		delete psT;
	}

	psResTypes.clear();
}


/* Release all the resources currently loaded but keep the resource load functions */
void resReleaseAllData()
{
	for (RES_TYPE* psT : psResTypes)
	{
		mutating_list_iterate(psT->psRes, [psT](RES_DATA* psRes)
		{
			if (psRes->usage == 0)
			{
				debug(LOG_NEVER, "resReleaseAllData: %s resource: %s(%04x) not used", psT->aType, psRes->aID, psRes->HashedID);
			}
			if (psT->release != nullptr)
			{
				psT->release(psRes->pData);
			}
			free(psRes);
			return IterationResult::CONTINUE_ITERATION;
		});
		psT->psRes.clear();
	}
}


// release the data for a particular block ID
void resReleaseBlockData(SDWORD blockID)
{
	for (RES_TYPE* psT : psResTypes)
	{
		mutating_list_iterate(psT->psRes, [psT, blockID](std::list<RES_DATA*>::iterator resIt)
		{
			RES_DATA* psRes = *resIt;
			if (psRes->blockID != blockID)
			{
				return IterationResult::CONTINUE_ITERATION;
			}
			if (psRes->usage == 0)
			{
				debug(LOG_NEVER, "resReleaseBlockData: %s resource: %s(%04x) not used", psT->aType, psRes->aID,
					psRes->HashedID);
			}
			if (psT->release != nullptr)
			{
				psT->release(psRes->pData);
			}

			psT->psRes.erase(resIt);
			free(psRes);
			return IterationResult::CONTINUE_ITERATION;
		});
	}
}
