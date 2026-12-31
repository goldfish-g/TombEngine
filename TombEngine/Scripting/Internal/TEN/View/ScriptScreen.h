#pragma once
#include "Game/effects/DisplaySprite.h"
#include "Math/Math.h"

// Builders place their pictures and texts on the screen they have: 16:9, and where they count in
// pixels, 1920 x 1080.
//
// A phone or a tablet has another shape. The game fills it, and what scripts draw goes along:
// - A picture that covers the screen and through which the game is seen, such as a dark edge or a tint,
//   covers this one as well. If it is empty at the edges, such as a box of text, it is shown whole.
// - A picture that covers the screen and hides the game, such as a note to read or the picture behind a
//   title, is shown whole, in a 16:9 frame with black around it, and with it all else scripts draw.
//   One of a single colour has no shape to keep and covers the screen.
// - A bar along the top or the bottom keeps its share of the width and the height. Any other picture that
//   lies whole on a 16:9 screen does so on this one.
// What lies on a box, such as the texts in it, stays there and is as large as there on a 16:9 screen.
// Small pictures, and texts beside them, that would come too close to each other on a narrower screen lie as they
// do on a 16:9 one.
// Films, and the pictures shown while a level loads, are whole too.
//
// On every screen texts have the room and break at the words they do at 1920 x 1080.
namespace TEN::Scripting::ScriptScreen
{
	// Whether the game's screen is a phone's or a tablet's, and whether it has another shape than 16:9 to 16:10.
	bool IsHandheld();
	bool TestFrameNeed();

	// Finds the picture that hides the game, if there is one. Called when scripts have placed theirs.
	void UpdateFrame();

	// Size of the screen in the pixels scripts work in.
	Vector2 GetSize();

	// Layout of a picture.
	TEN::Effects::DisplaySprite::DisplaySpriteLayoutData GetSpriteLayout(const TEN::Effects::DisplaySprite::DisplaySprite& displaySprite, float spriteAspect, float screenAspect);

	// Layout for the corners a script asks for. Where what it places at them goes along with the picture, they are
	// those on a 16:9 screen.
	TEN::Effects::DisplaySprite::DisplaySpriteLayoutData GetAnchorLayout(const TEN::Effects::DisplaySprite::DisplaySprite& displaySprite, float spriteAspect, float screenAspect);

	// What is black beside a picture that hides the game: areas in display space (left, top, right, bottom).
	std::vector<Vector4> GetFrameSides();
	float				 GetFrameAlpha();
	int					 GetFramePriority();

	// Texts of scripts, in the pixels scripts work in. They are gathered through a game frame
	// and drawn together, clear of the edges and of the touch buttons at the top.
	void AddText(const std::string& string, const Vector2& pos, const Vector2& area, const Color& color, float scale, int flags);
	void DrawTexts();
}
