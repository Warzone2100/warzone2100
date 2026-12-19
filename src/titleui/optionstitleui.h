// SPDX-License-Identifier: GPL-2.0-or-later

/*
	This file is part of Warzone 2100.
	Copyright (C) 2025  Warzone 2100 Project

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
/** \file
 *  Options Title UI.
 */

#pragma once

#include "titleui.h"
#include "options/optionsforms.h"

#include <nonstd/optional.hpp>
using nonstd::optional;
using nonstd::nullopt;

class MenuScreenFrame;

class WzOptionsTitleUI : public WzTitleUI
{
public:
	WzOptionsTitleUI(std::shared_ptr<WzTitleUI> parent);
	virtual ~WzOptionsTitleUI();
	virtual void start() override;
	virtual TITLECODE run() override;
	virtual void render() override;
	void screenSizeDidChange(unsigned int oldWidth, unsigned int oldHeight, unsigned int newWidth, unsigned int newHeight) override;

	std::shared_ptr<WzTitleUI> getParentTitleUI();
	const std::shared_ptr<OptionsBrowserForm>& getOptionsBrowserForm() const { return optionsBrowserForm; }
	const std::shared_ptr<MenuScreenFrame>& getFrame() const { return frame; }

private:
	std::shared_ptr<W_SCREEN> screen;
	std::shared_ptr<WzTitleUI> parent;
	std::shared_ptr<OptionsBrowserForm> optionsBrowserForm;
	std::shared_ptr<MenuScreenFrame> frame;
	bool bAlreadyStarted = false;
};
