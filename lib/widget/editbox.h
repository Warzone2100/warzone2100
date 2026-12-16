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
/** @file
 *  Definitions for the edit box functions.
 */

#ifndef __INCLUDED_LIB_WIDGET_EDITBOX_H__
#define __INCLUDED_LIB_WIDGET_EDITBOX_H__

#include "widget.h"
#include "widgbase.h"
#include "lib/framework/wzstring.h"
#include <functional>

/* Edit Box states */
#define WEDBS_FIXED		0x0001		// No editing is going on
#define WEDBS_INSERT	0x0002		// Insertion editing
#define WEDBS_OVER		0x0003		// Overwrite editing
#define WEDBS_MASK		0x000f		//
#define WEDBS_HILITE	0x0010		//
#define WEDBS_DISABLE   0x0020		// disable button from selection

struct EditBoxDisplayCache {
	WzText wzDisplayedText;
	WzText modeText;
};

class W_EDITBOX : public WIDGET
{

public:
	W_EDITBOX(W_EDBINIT const *init);
	W_EDITBOX();
	~W_EDITBOX();

	void clicked(W_CONTEXT *psContext, WIDGET_KEY key = WKEY_PRIMARY) override;
	void simulateClick(W_CONTEXT *psContext, bool silenceClickAudio = false, WIDGET_KEY key = WKEY_PRIMARY);
	void highlight(W_CONTEXT *psContext) override;
	void highlightLost() override;
	void focusLost() override;
	void run(W_CONTEXT *psContext) override;
	void display(int xOffset, int yOffset) override;
	void geometryChanged() override;

	void stopEditing();
	bool isEditing();

	// The edit box being edited, if any
	static std::shared_ptr<W_EDITBOX> currentEditBox();

	bool isGamepadCursorMagnetTarget() const override
	{
		return (state & WEDBS_DISABLE) == 0;
	}

	void setState(unsigned state) override;
	WzString getString() const override;
	void setString(WzString string) override;
	void setPlaceholder(WzString value);
	void setPlaceholderTextColor(optional<PIELIGHT> fixedPlaceholderTextColor);
	/// The text's and the cursor's colors (instead of the form colors)
	void setTextColor(optional<PIELIGHT> color);
	void setCursorColor(optional<PIELIGHT> color);
	/// Shows a dot for each character in place of the text (ex. for a password)
	void setMasked(bool value);
	void setMaxStringSize(int size);
	/// Enter types a new line, and Ctrl+Enter finishes (for a box that draws the text over several lines itself)
	void setMultiline(bool value) { multiline = value; }

	void setTip(std::string string) override;
	std::string getTip() override
	{
		return pTip;
	}

	void setBoxColours(PIELIGHT first, PIELIGHT second, PIELIGHT background);

	typedef std::function<void (W_EDITBOX&)> OnReturnHandler;
	void setOnReturnHandler(const OnReturnHandler& func);
	void setOnEscapeHandler(const OnReturnHandler& func);
	void setOnEditingStoppedHandler(const OnReturnHandler& func);

	typedef std::function<WzString (const WzString&)> OnPasteTransformFunc;
	void setOnPasteTransformFunc(const OnPasteTransformFunc& func);

	typedef std::function<bool (W_EDITBOX&)> OnTabHandler; // Returns true if the editbox should be done processing the current input
	void setOnTabHandler(const OnTabHandler& func);

	/// Up (-1) and Down (1), for a box whose owner lays the text out over several lines
	typedef std::function<void (W_EDITBOX&, int direction)> OnVerticalMoveHandler;
	void setOnVerticalMoveHandler(const OnVerticalMoveHandler& func) { onVerticalMove = func; }

	UDWORD		state;						// The current edit box state
	WzString	aText;						// The text in the edit box
	WzString	placeholderText;
	iV_fonts	FontID;
	int			blinkOffset;				// Cursor should be visible at time blinkOffset.
	int			maxStringSize;				// max characters string will accept
	int			insPos;						// The insertion point in the buffer
	int			printStart;					// Where in the string appears at the far left of the box
	int			printChars;					// The number of characters appearing in the box
	int			printWidth;					// The pixel width of the characters in the box
	WIDGET_DISPLAY	pBoxDisplay;			// Optional callback to display the edit box background.
	SWORD HilightAudioID;					// Audio ID for form clicked sound
	SWORD ClickedAudioID;					// Audio ID for form hilighted sound
	SWORD ErrorAudioID;						// Audio ID for error sound
	WIDGET_AUDIOCALLBACK AudioCallback;		// Pointer to audio callback function

private:
	void initialise();  // Moves the cursor to the end.
	void delCharRight();
	void delCharLeft();
	bool insertChar(WzUniCodepoint ch);
	bool overwriteChar(WzUniCodepoint ch);
	/// Whether the character can go in the text: one the font can draw, a line break in a multiline box, or anything
	/// in a masked box (its bullets are drawn, not its characters)
	bool canTake(uint32_t codepoint) const;
	void fitStringStart();  // Calculate how much of the start of a string can fit into the edit box
	void fitStringEnd();
	void setCursorPosPixels(int xPos);
	void pasteFromClipboard();
	/// The text as the box shows it
	WzString shownText() const;

	PIELIGHT boxColourFirst, boxColourSecond, boxColourBackground;
	optional<PIELIGHT> fixedPlaceholderTextColor;
	optional<PIELIGHT> fixedTextColor;
	optional<PIELIGHT> fixedCursorColor;
	EditBoxDisplayCache displayCache;
	bool suppressAudioCallback = false;
	bool masked = false;
	bool multiline = false;
	OnVerticalMoveHandler onVerticalMove = nullptr;
	OnReturnHandler	onRetHandler = nullptr;
	OnTabHandler onTabHandler = nullptr;
	OnReturnHandler onEscHandler = nullptr;
	OnReturnHandler onEditingStoppedHandler = nullptr;
	OnPasteTransformFunc onPasteTransformFunc = nullptr;
	std::string pTip;	// The tool tip for the edit box
};

#endif // __INCLUDED_LIB_WIDGET_EDITBOX_H__
