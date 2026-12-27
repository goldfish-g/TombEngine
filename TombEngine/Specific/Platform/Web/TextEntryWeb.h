#pragma once

#ifdef SDL_PLATFORM_EMSCRIPTEN

#include "Specific/Input/InputAction.h"

namespace TEN::Platform
{
	// Text entry for players with a touchscreen. TombEngine has no text field to offer its
	// scripts, so one that wants a name or a line of chat asks for every letter key, each
	// frame, and builds the text itself. The touch controls have no such keys.
	//
	// So the engine watches which keys scripts ask for. One that asks for Backspace and every
	// letter, or every digit, is letting the player type, and the page then shows a text field (see
	// tenWebTextEntry in Tools/WebGL/pre.js), which brings up the device's own keyboard. What
	// is typed there reaches the script as the key presses of a keyboard.
	//
	// Some scripts stop the game for a screen of their own that nothing but Return or Escape
	// closes. Players without a keyboard could only leave the game there, so the page then
	// shows the field's buttons alone.

	// A script asks whether a key is pressed.
	void NoteAskedKey(TEN::Input::ActionID actionID);

	// Presses the next typed key, if any. Called whenever the engine reads its input devices.
	void ReadTextEntry(std::unordered_map<int, float>& keyMap);
}

#endif
