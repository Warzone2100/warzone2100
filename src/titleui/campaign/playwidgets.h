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

#ifndef __INCLUDED_SRC_TITLEUI_CAMPAIGN_PLAYWIDGETS_H__
#define __INCLUDED_SRC_TITLEUI_CAMPAIGN_PLAYWIDGETS_H__

/**
 * What the Campaign, Challenges and Tutorial screens share: their title UI (a menu frame on its own screen), images
 * drawn to fill a box, and map thumbnails made on a worker. Their key hints are MenuKeyHints (menukeyhints.h).
 */

#include "lib/framework/frame.h"
#include "lib/framework/geometry.h"
#include "lib/widget/widget.h"

#include "../titleui.h"
#include "../menu/menukeyhints.h"
#include "../menu/menuwidgets.h"

#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace gfx_api
{
	struct texture;
}
class MapThumbnailWorker;
struct MapDetailsResult;
class MenuScreenFrame;
struct W_SCREEN;

/// An image as a texture, with its size
struct PlayImage
{
	std::unique_ptr<gfx_api::texture> texture;
	int width = 0;
	int height = 0;

	PlayImage();
	PlayImage(PlayImage &&other);
	PlayImage &operator=(PlayImage &&other);
	~PlayImage();
	bool valid() const { return texture != nullptr && width > 0 && height > 0; }
};

/// A PNG in memory, or a file in the search path, as an image (invalid if it can't be read)
PlayImage playLoadImage(const std::vector<unsigned char> &pngData);
PlayImage playLoadImageFile(const char *path);

/// Draws the image to fill the rectangle, cut at its edges (`focusY` 0 keeps its top, 1 its bottom). Without an
/// image, a well with the placeholder icon
void playDrawImageCover(const PlayImage *image, const WzRect &rect, MenuSkin &skin, MenuIcon placeholder, float focusY = 0.5f);

/// Map thumbnails by level name, made on a worker as they're asked for. `onArrived` runs when one is ready
class PlayMapThumbnails : public std::enable_shared_from_this<PlayMapThumbnails>
{
public:
	typedef std::function<void (const std::string &levelName)> OnArrived;
	static std::shared_ptr<PlayMapThumbnails> make(const OnArrived &onArrived);
	~PlayMapThumbnails();

	/// The level's map thumbnail: nullptr until it's made, or if the map can't be read
	const PlayImage *thumbnail(const std::string &levelName, bool ask = true);

private:
	void request(const std::string &levelName);
	void deliver(MapDetailsResult &result);

	OnArrived onArrived;
	std::unique_ptr<MapThumbnailWorker> worker;
	std::unordered_map<std::string, PlayImage> images;
	std::unordered_set<std::string> asked;
	std::unordered_set<std::string> missing;
};

/// A screen of the Play menus: a menu frame on its own widget screen. Back returns to the screen it was opened from
class WzPlayTitleUI : public WzTitleUI
{
public:
	explicit WzPlayTitleUI(std::shared_ptr<WzTitleUI> parent);

	void start() override;
	TITLECODE run() override;
	void render() override;
	void screenSizeDidChange(unsigned int oldWidth, unsigned int oldHeight, unsigned int newWidth, unsigned int newHeight) override;

	const std::shared_ptr<W_SCREEN> &getScreen() const { return screen; }
	const std::shared_ptr<MenuScreenFrame> &getFrame() const { return frame; }
	/// To the screen it was opened from (the main menu if there's none)
	void goBack();

protected:
	virtual std::shared_ptr<MenuScreenFrame> makeFrame() = 0;
	/// The menu's name for the activity manager (ex. "Campaign")
	virtual const char *activityName() const = 0;

private:
	std::shared_ptr<WzTitleUI> parent;
	std::shared_ptr<W_SCREEN> screen;
	std::shared_ptr<MenuScreenFrame> frame;
};

/// One part of a Play screen, for tests: what it is, where (screen coordinates), and its state
struct PlayPart
{
	std::string name;  ///< ex. "panel", "row:1", "detail", "button:start"
	WzRect rect;
	bool shown = true;
	bool selected = false;
	int minHeight = 0; ///< the least height it may have (touch targets), 0 if none
	std::string text;
};

/// Whether the widget and every parent of it are shown
bool playShownOnScreen(const std::shared_ptr<WIDGET> &widget);

WzString playFromUtf8(const std::string &text);
/// "24:10" or "1:02:03", for a time in seconds
std::string playFormatDuration(int seconds);

#endif // __INCLUDED_SRC_TITLEUI_CAMPAIGN_PLAYWIDGETS_H__
