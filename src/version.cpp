/*
	This file is part of Warzone 2100.
	Copyright (C) 2007  Giel van Schijndel
	Copyright (C) 2007-2020  Warzone 2100 Project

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

#include "lib/framework/frame.h"
#include "lib/framework/debug.h"
#include "lib/framework/string_ext.h"
#include "lib/framework/stdio_ext.h"
#include "version.h"
#include "stringdef.h"

#include <algorithm>
#include <cstdlib>
#include <vector>
#include <regex>
#include <utility>
#include <sstream>

using nonstd::optional;
using nonstd::nullopt;

#include "build_tools/autorevision.h"

static const char vcs_branch_cstr[] = VCS_BRANCH;
static const char vcs_tag[] = VCS_TAG;

optional<TagVer> version_extractVersionNumberFromTag(const std::string& tag)
{
    std::istringstream parser(tag);
	// Remove "v/" or "v" prefix (as in "v3.2.2"), if present
    if (parser.peek() == 'v')  parser.get(); // skip
    if (parser.peek() == '/')  parser.get(); // skip
	TagVer result;
	parser >> result.version[0];
    if (parser.fail())
    {
        return nullopt;
    }
	for (int i = 1; i < 3; i++)
    {
        parser.get(); // skip any separator
        parser >> result.version[i];
        if (parser.fail())
        {
            return nullopt;
        }
    }
	if (!parser.eof())
		{
			// it has "-rc/beta1.." suffix
			if (parser.peek() == '-') parser.get(); // skip
			parser.read(result.qualifier, TAGVER_MAX_QUALIF_LEN - 1);
			result.qualifier[TAGVER_MAX_QUALIF_LEN - 1] = 0;
			if (parser.fail() && !parser.eof())
			{
				return nullopt;
			}
			// must terminate now
			if (!parser.eof())
			{
				return nullopt;
			}
		}
	return result;
}

/** Obtain the versioned application-data / config writedir folder name
 *  If on a tag, this is "Warzone 2100" / "warzone2100"
 *  If not on a tag, this is "Warzone 2100 <branch>" / "warzone2100-<branch>"
 *  If no branch is defined, this is "Warzone 2100 <VCS_EXTRA>" / "warzone2100-<VCS_EXTRA>"
 */
std::string version_getVersionedAppDirFolderName()
{
	std::string versionedWriteDirFolderName;
	std::string versionedWriteDirFolderNameSuffix;

#if defined(WZ_OS_WIN) || defined(WZ_OS_MAC)
	versionedWriteDirFolderName = "Warzone 2100";
#else
	versionedWriteDirFolderName = "warzone2100";
#endif

	if (strlen(vcs_tag))
	{
		// release builds now use a stable config directory name, with no suffix
		versionedWriteDirFolderNameSuffix.clear();
	}
	else if (strlen(vcs_branch_cstr))
	{
#if defined(WZ_USE_MASTER_BRANCH_APP_DIR)
		// To ease testing new branches with existing files
		// default to using "master" as the branch name
		// if WZ_USE_MASTER_BRANCH_APP_DIR is defined
		versionedWriteDirFolderNameSuffix = "master";
#else
		versionedWriteDirFolderNameSuffix = vcs_branch_cstr;
#endif
	}
	else
	{
		// not a branch or a tag, so we are detached most likely.
		std::string vcs_extra_str = VCS_EXTRA;
		// remove any spaces from VCS_EXTRA
		vcs_extra_str.erase(std::remove(vcs_extra_str.begin(), vcs_extra_str.end(), ' '), vcs_extra_str.end());
		versionedWriteDirFolderNameSuffix = vcs_extra_str;
	}

	// the suffix must be a single folder name on every platform (a branch name may contain a '/', for example)
	std::replace_if(versionedWriteDirFolderNameSuffix.begin(), versionedWriteDirFolderNameSuffix.end(), [](char c) {
		return static_cast<unsigned char>(c) < 0x20 || strchr("/\\:*?\"<>|", c) != nullptr;
	}, '-');

	if (!versionedWriteDirFolderNameSuffix.empty())
	{
#if defined(WZ_OS_WIN) || defined(WZ_OS_MAC)
		versionedWriteDirFolderName += " ";
#else
		versionedWriteDirFolderName += "-";
#endif
		versionedWriteDirFolderName += versionedWriteDirFolderNameSuffix;
	}
	return versionedWriteDirFolderName;
}

/** Obtain the versioned application-data / config "mods" folder path
 *  If on a tag, this is "mods/<tag version>/"
 *  If not on a tag, this is "mods/" (as non-tagged builds have versioned parent config folders)
 */
std::string version_getVersionedModsFolderPath(std::string subFolders /*= ""*/)
{
	std::string versionedModsFolderPath;
	if (strlen(VCS_TAG))
	{
		versionedModsFolderPath = "mods/" VCS_TAG;
	}
	else
	{
		versionedModsFolderPath = "mods";
	}
	if (!subFolders.empty())
	{
		versionedModsFolderPath += "/";
		versionedModsFolderPath += subFolders;
	}
	return versionedModsFolderPath;
}


/** Composes a nicely formatted version string.
* Determine if we are on a tag (which will NOT show the hash)
* or a branch (which WILL show the hash)
* or in a detached state (which WILL show the hash)
*/
const char *version_getVersionString()
{
	static const char *version_string = nullptr;

	if (version_string == nullptr)
	{
		if (strlen(vcs_tag))
		{
			version_string = vcs_tag;
		}
		else if (strlen(vcs_branch_cstr))
		{
			version_string = (VCS_BRANCH " " VCS_SHORT_HASH);
		}
		else
		{
			// not a branch or a tag, so we are detached most likely.
			version_string = VCS_EXTRA;
		}
	}

	return version_string;
}

const char *version_getBuildIdentifier()
{
	if (strlen(vcs_tag))
	{
		return vcs_tag;
	}
	else if (strlen(vcs_branch_cstr))
	{
		return vcs_branch_cstr;
	}
	// not a branch or a tag, so we are detached most likely.
	return VCS_EXTRA;
}

const char *version_getShortCommitHash()
{
	return VCS_SHORT_HASH;
}

const char *version_getLatestTag()
{
	if(strlen(VCS_TAG))
	{
		return VCS_TAG;
	}
	// this is non empty for sure!
	return VCS_MOST_RECENT_TAGGED_VERSION;
}

const char *version_getVcsFullHash()
{
	return VCS_FULL_HASH;
}

// The upstream source ref (for links into the official repository) that this build corresponds to:
// - the tag, for tagged builds
// - the full commit hash, for other official builds
// - "master", for all other builds (a fork's commit may not exist upstream)
std::string version_getUpstreamSourceRef()
{
	if (strlen(vcs_tag))
	{
		return vcs_tag;
	}
	if (strcmp(PACKAGE_DISTRIBUTOR, "wz2100.net") == 0 && strlen(VCS_FULL_HASH))
	{
		return VCS_FULL_HASH;
	}
	return "master";
}

// The copyright notice designated in ATTRIBUTION.txt
// [Year] is the year of the committer date of the most recent commit
const char *version_getProjectCopyrightNotice()
{
	static const std::string notice = []() {
		// This function dates from 2026, so any build of it is from 2026 or later by definition
		int year = std::max(atoi(VCS_MOST_RECENT_COMMIT_YEAR), 2026);
		return "Copyright (C) 2005-" + std::to_string(year) + " Warzone 2100 Project";
	}();
	return notice.c_str();
}

const char *version_getOriginalReleaseCopyrightNotice()
{
	return "Copyright (C) 1999-2004 Eidos Interactive";
}

// Should follow the form:
// - warzone2100@TAG_NAME (for tagged builds)
// - warzone2100@FULL_COMMIT_HASH (for other builds)
std::string version_getBuildIdentifierReleaseString()
{
	std::string buildReleaseStr = "warzone2100@";
	if (strlen(vcs_tag))
	{
		// always use the tag directly
		buildReleaseStr += vcs_tag;
	}
	else
	{
		// if not a tag, use the full commit hash
		buildReleaseStr += VCS_FULL_HASH;
	}
	return buildReleaseStr;
}

// For tagged builds this will return either:
//	- "release" (for release tags)
//	- "preview" (for tags with a trailing qualifier, like "4.0.0-beta1")
// For other builds, this will return:
//	- "development"
std::string version_getBuildIdentifierReleaseEnvironment()
{
	std::string buildReleaseEnvironmentStr;
	if (strlen(vcs_tag))
	{
		optional<TagVer> tagVersion = version_extractVersionNumberFromTag(vcs_tag);
		if (tagVersion.has_value() && strlen(tagVersion.value().qualifier) != 0)
		{
			buildReleaseEnvironmentStr = "preview";
		}
		else
		{
			buildReleaseEnvironmentStr = "release";
		}
	}
	else
	{
		// if not a tag, "development" environment
		buildReleaseEnvironmentStr = "development";
	}
	return buildReleaseEnvironmentStr;
}

/** Composes a nicely formatted version string.
*
*/
const char *version_getFormattedVersionString(bool translated /* = true */)
{
	static char versionString[MAX_STR_LENGTH] = {'\0'};

	// Compose the working copy state string
#if (VCS_WC_MODIFIED)
	// TRANSLATORS: Printed when compiling with uncommitted changes
	const char *wc_state = (translated) ? _(" (modified locally)") : " (modified locally)";
#else
	const char *wc_state = "";
#endif
	// Compose the build type string
#ifdef DEBUG
	// TRANSLATORS: Printed in Debug builds
	const char *build_type = (translated) ? _(" - DEBUG") : " - DEBUG";
#else
	const char *build_type = "";
#endif

	// Construct the version string
	// TRANSLATORS: This string looks as follows when expanded.
	// "Version: <version name/number>, <working copy state>,
	// Built: <BUILD DATE><BUILD TYPE>"
	snprintf(versionString, MAX_STR_LENGTH, (translated) ? _("Version: %s,%s Built: %s%s") : "Version: %s,%s Built: %s%s", version_getVersionString(), wc_state, getCompileDate(), build_type);

	return versionString;
}

// Returns a user-agent string, following typical formats & best-practices for HTTP(S) requests
std::string version_getHTTPUserAgentString()
{
	std::string userAgentString = "Warzone2100/";
	bool includeCompatible = false;
	if (strlen(vcs_tag))
	{
		userAgentString += vcs_tag;
	}
	else
	{
		// use VCS_MOST_RECENT_TAGGED_VERSION
		userAgentString += VCS_MOST_RECENT_TAGGED_VERSION;
		includeCompatible = true;
	}

	// following best-practices, include a comment with details & descriptive url
	userAgentString += " (";
	if (includeCompatible)
	{
		userAgentString += "compatible; ";
	}
	userAgentString += "+https://github.com/Warzone2100/warzone2100)";

	return userAgentString;
}

// VCS_ORIGIN as an https URL, or empty if there's none or it can't go in a user agent's comment
static std::string originURL(const std::string& origin)
{
	for (char c : origin)
	{
		const unsigned char u = static_cast<unsigned char>(c);
		if (u <= 0x20 || u >= 0x7F || c == '(' || c == ')' || c == ';' || c == '\\')
		{
			return {};
		}
	}
	std::string path = origin;
	// An SCP-style remote's host:path becomes host/path (a host:port stays)
	const size_t colon = path.find(':');
	if (colon != std::string::npos && colon < path.find('/'))
	{
		const size_t portEnd = std::min(path.find('/', colon), path.size());
		const auto isDigit = [](char c) { return c >= '0' && c <= '9'; };
		const bool isPort = portEnd > colon + 1 && std::all_of(path.begin() + colon + 1, path.begin() + portEnd, isDigit);
		if (!isPort)
		{
			if (colon + 1 < path.size() && path[colon + 1] == '/')
			{
				path.erase(colon, 1);
			}
			else
			{
				path[colon] = '/';
			}
		}
	}
	if (path.empty() || path.front() == '/')
	{
		return {};
	}
	return "https://" + path;
}

static std::string makeOriginUserAgentString(const std::string& tag, const std::string& mostRecentTaggedVersion,
	const std::string& origin)
{
	std::string userAgentString = "Warzone2100/" + (tag.empty() ? mostRecentTaggedVersion : tag);
	std::string comment = tag.empty() ? "compatible" : "";
	const std::string url = originURL(origin);
	if (!url.empty())
	{
		comment += (comment.empty() ? "+" : "; +") + url;
	}
	if (!comment.empty())
	{
		userAgentString += " (" + comment + ")";
	}
	return userAgentString;
}

std::string version_getOriginUserAgentString()
{
	return makeOriginUserAgentString(vcs_tag, VCS_MOST_RECENT_TAGGED_VERSION, VCS_ORIGIN);
}
