#include "framework.h"
#include "Specific/Platform/Web/TextEntryWeb.h"

#ifdef SDL_PLATFORM_EMSCRIPTEN

#include <bitset>
#include <emscripten/em_macros.h>
#include <SDL3/SDL_timer.h>

#include "Specific/Input/Bindings.h"
#include "Specific/Input/TouchControls.h"

using namespace TEN::Input;

namespace TEN::Platform
{
	// What the page may ask to type besides characters, which are sent as their code point.
	enum class TypedKey
	{
		Backspace = -1,
		Confirm	  = -2,
		Cancel	  = -3
	};

	// Input readings a script may skip asking for text before the entry counts as closed.
	constexpr auto CLOSE_DELAY = 5;

	// Milliseconds without a reading, as while a level loads, before the field is taken away.
	constexpr auto SILENCE_LIMIT = 3000;

	// Keys of a US keyboard, by which the scripting API names them. Shift gives the second.
	struct CharacterKey
	{
		ActionID Key	 = ActionID::Count;
		char	 Plain	 = 0;
		char	 Shifted = 0;
	};

	constexpr auto CHARACTER_KEYS = std::array<CharacterKey, 21>
	{
		CharacterKey{ In::Space,		' ',  0 },
		CharacterKey{ In::Num1,			'1',  '!' },
		CharacterKey{ In::Num2,			'2',  '@' },
		CharacterKey{ In::Num3,			'3',  '#' },
		CharacterKey{ In::Num4,			'4',  '$' },
		CharacterKey{ In::Num5,			'5',  '%' },
		CharacterKey{ In::Num6,			'6',  '^' },
		CharacterKey{ In::Num7,			'7',  '&' },
		CharacterKey{ In::Num8,			'8',  '*' },
		CharacterKey{ In::Num9,			'9',  '(' },
		CharacterKey{ In::Num0,			'0',  ')' },
		CharacterKey{ In::Minus,		'-',  '_' },
		CharacterKey{ In::Equals,		'=',  '+' },
		CharacterKey{ In::BracketLeft,	'[',  '{' },
		CharacterKey{ In::BracketRight, ']',  '}' },
		CharacterKey{ In::Backslash,	'\\', '|' },
		CharacterKey{ In::Semicolon,	';',  ':' },
		CharacterKey{ In::Apostrophe,	'\'', '"' },
		CharacterKey{ In::Comma,		',',  '<' },
		CharacterKey{ In::Period,		'.',  '>' },
		CharacterKey{ In::Slash,		'/',  '?' }
	};

	// The game's thread only.
	static auto AskedKeys	 = std::bitset<(int)ActionID::Count>{};
	static auto Unasked		 = 0;
	static auto PressedKey	 = ActionID::Count;
	static auto CancelKey	 = ActionID::Count;
	static auto IsCharacter	 = false;			   // Whether the pressed key is one of the text.
	static auto TakenHistory = std::vector<bool>{}; // For each character typed, whether the script took it.

	// Shared with the page's thread.
	static auto TypedMutex = std::mutex{};
	static auto TypedKeys  = std::deque<int>{};
	static auto IsOpen	   = std::atomic<bool>(false);
	static auto EntryCount = std::atomic<int>(0);
	static auto CanCancel  = std::atomic<bool>(false);
	static auto LastRead   = std::atomic<Uint64>(0);

	static bool AreKeysAsked(ActionID first, ActionID last)
	{
		for (int i = (int)first; i <= (int)last; i++)
		{
			if (!AskedKeys[i])
				return false;
		}

		return true;
	}

	static bool IsTextAsked()
	{
		return AskedKeys[(int)In::Backspace] && (AreKeysAsked(In::A, In::Z) || AreKeysAsked(In::Num1, In::Num0));
	}

	static void SetOpen(bool isOpen)
	{
		auto lock = std::lock_guard<std::mutex>(TypedMutex);
		TypedKeys.clear();
		TakenHistory.clear();
		PressedKey = ActionID::Count;
		Unasked = 0;
		IsOpen = isOpen;
		if (isOpen)
			EntryCount++;
	}

	static bool TakeTypedKey(int& key)
	{
		auto lock = std::lock_guard<std::mutex>(TypedMutex);
		if (TypedKeys.empty())
			return false;

		key = TypedKeys.front();
		TypedKeys.pop_front();
		return true;
	}

	static ActionID GetCharacterKey(int character, bool& isShifted)
	{
		isShifted = (character >= 'A' && character <= 'Z');
		if (isShifted || (character >= 'a' && character <= 'z'))
			return (ActionID)((int)In::A + (character - (isShifted ? 'A' : 'a')));

		for (const auto& key : CHARACTER_KEYS)
		{
			if (character != key.Plain && character != key.Shifted)
				continue;

			isShifted = (character != key.Plain);
			return key.Key;
		}

		return ActionID::Count;
	}

	static void Press(std::unordered_map<int, float>& keyMap, ActionID actionID)
	{
		keyMap[g_Bindings.GetBoundKeyID(BindingProfileID::Raw, actionID)] = 1.0f;
	}

	void NoteAskedKey(ActionID actionID)
	{
		if ((int)actionID >= 0 && (int)actionID < (int)ActionID::Count)
			AskedKeys[(int)actionID] = true;
	}

	void ReadTextEntry(std::unordered_map<int, float>& keyMap)
	{
		LastRead = SDL_GetTicks();

		// A key was pressed for the time since the last reading: now it is released, as a script
		// only sees the next press of a key after that. A script stops asking for characters
		// once its text is full, so whether it took this one is whether it asked for its key.
		if (PressedKey != ActionID::Count)
		{
			if (IsCharacter)
				TakenHistory.push_back(AskedKeys[(int)PressedKey]);

			PressedKey = ActionID::Count;
			AskedKeys.reset();
			return;
		}

		if (!IsOpen)
		{
			if (IsTextAsked() && AreTouchControlsVisible())
				SetOpen(true);
		}
		else
		{
			// A full text doesn't ask for letters, but still for Backspace.
			Unasked = AskedKeys[(int)In::Backspace] ? 0 : (Unasked + 1);
			if (Unasked >= CLOSE_DELAY)
				SetOpen(false);
		}

		if (IsOpen && Unasked == 0)
		{
			CancelKey = AskedKeys[(int)In::Escape] ? In::Escape : (AskedKeys[(int)In::Tab] ? In::Tab : ActionID::Count);
			CanCancel = (CancelKey != ActionID::Count);
		}

		AskedKeys.reset();

		int key = 0;
		while (IsOpen && PressedKey == ActionID::Count && TakeTypedKey(key))
		{
			bool isShifted = false;
			IsCharacter = (key >= 0);

			switch (key)
			{
			case (int)TypedKey::Confirm:
				PressedKey = In::Return;
				break;

			case (int)TypedKey::Cancel:
				PressedKey = CancelKey;
				break;

			case (int)TypedKey::Backspace:
				// Deletes from the script's text only what went into it.
				if (TakenHistory.empty() || TakenHistory.back())
					PressedKey = In::Backspace;

				if (!TakenHistory.empty())
					TakenHistory.pop_back();
				break;

			default:
				PressedKey = GetCharacterKey(key, isShifted);
				if (PressedKey == ActionID::Count)
					TakenHistory.push_back(false);
				break;
			}

			if (PressedKey == ActionID::Count)
				continue;

			Press(keyMap, PressedKey);
			if (isShifted)
				Press(keyMap, In::Shift);
		}
	}
}

// For the page: 0 while no script asks for text, else 1, 2 more if it can be cancelled, and
// from the third bit on the entry's number, which tells one from the next.
extern "C" EMSCRIPTEN_KEEPALIVE int TENWebGetTextEntry()
{
	using namespace TEN::Platform;

	if (!IsOpen || (SDL_GetTicks() - LastRead) > SILENCE_LIMIT)
		return 0;

	return (EntryCount << 2) | (CanCancel ? 2 : 0) | 1;
}

// From the page: a character typed (its code point), or one of TypedKey.
extern "C" EMSCRIPTEN_KEEPALIVE void TENWebTypeKey(int key)
{
	using namespace TEN::Platform;

	auto lock = std::lock_guard<std::mutex>(TypedMutex);
	if (IsOpen)
		TypedKeys.push_back(key);
}

#endif
