#include "framework.h"
#include "Game/ArmsRace/ArmsRace.h"

// Arms Race (level 3457 on TRCustoms), by JesseG (wolfcheese): what is written over the game, its menus, languages and music.
// Adapted from https://github.com/wolfcheese/ArmsRace, published there in 2022 without a licence file; used
// here with credit. Runs only for a game whose scripts turn it on (see ArmsRace.h).

#include <SDL3/SDL.h>

#include "Game/control/control.h"
#include "Game/gui.h"
#include "Game/GuiObjects.h"
#include "Game/items.h"
#include "Game/Lara/lara.h"
#include "Game/Lara/lara_fire.h"
#include "Game/Lara/lara_helpers.h"
#include "Game/savegame.h"
#include "Game/Setup.h"
#include "Renderer/Renderer.h"
#include "Scripting/Include/Flow/ScriptInterfaceFlowHandler.h"
#include "Scripting/Internal/LanguageScript.h"
#include "Sound/sound.h"
#include "Specific/clock.h"
#include "Specific/configuration.h"
#include "Specific/EngineMain.h"
#include "Specific/Input/Input.h"
#include "Specific/level.h"
#include "Specific/Video/Video.h"

using namespace TEN::Gui;
using namespace TEN::Input;
using namespace TEN::Renderer;
using namespace TEN::Renderer::Structures;

namespace TEN::ArmsRace
{
	constexpr auto ENGLISH_STRING_INDEX = 0;
	constexpr auto FRENCH_STRING_INDEX	= 3;

	constexpr auto FREEZE_BAR_FRAME_COUNT = 120;
	constexpr auto GAME_OVER_FRAME_COUNT  = 60;
	constexpr auto AMMO_TEXT_LENGTH		  = 13;

	constexpr auto CENTER_FLAGS = (int)PrintStringFlags::Center | (int)PrintStringFlags::Outline;
	constexpr auto LINE_SPACING = 30;

	// Position of the entry this game adds to the options.
	constexpr auto LANGUAGE_OPTION = 4;

	enum class GameOverOption
	{
		LoadGame,
		ExitToTitle,

		Count
	};

	enum class LanguageMenuOption
	{
		Language,
		Apply,
		Cancel,

		Count
	};

	struct Bars
	{
		std::unique_ptr<RendererHudBar> Freeze	= nullptr;
		std::unique_ptr<RendererHudBar> AntiGrav = nullptr;
		std::unique_ptr<RendererHudBar> Boss	= nullptr;
	};

	static auto StatusBars		 = Bars{};
	static int	SecondsLeft		 = NO_VALUE; // Time left of a timed object, shown while it runs.
	static int	NextSecondsLeft	 = NO_VALUE; // The same, gathered during a game frame.
	static bool IsFrench		 = false;
	static bool IsFrenchSelected = false;	 // In the menu, before it is applied.

	// Pictures with a French version, by the path of the English one.
	static auto FrenchPictures = std::unordered_map<std::string, std::string>{};

	// Languages

	// TombEngine has no setting for the language, so it is kept in a file of its own beside the settings.
	static std::string GetLanguageFilePath()
	{
		char* folder = SDL_GetPrefPath("TEN", "TombEngine");
		auto path = std::string((folder != nullptr) ? folder : "") + "ArmsRaceLanguage.txt";
		SDL_free(folder);
		return path;
	}

	void LoadLanguage()
	{
		auto file = std::ifstream(GetLanguageFilePath());
		auto name = std::string();
		file >> name;
		IsFrench = (name == "fr");
	}

	static void SetLanguage(bool isFrench)
	{
		IsFrench = isFrench;
		std::ofstream(GetLanguageFilePath(), std::ios::trunc) << (isFrench ? "fr" : "en");
		g_Renderer.SetLogo(GetLogoPath());
	}

	void AddFrenchPicture(const std::string& path, const std::string& frenchPath)
	{
		FrenchPictures.insert_or_assign(path, frenchPath);
	}

	std::string GetPicturePath(const std::string& path)
	{
		if (!Enabled || !IsFrench)
			return path;

		auto it = FrenchPictures.find(path);
		return ((it != FrenchPictures.end()) ? it->second : path);
	}

	const char* GetLogoPath()
	{
		return ((Enabled && IsFrench) ? "Textures/LogoFR.png" : "Textures/Logo.png");
	}

	const std::string& GetTranslation(const std::vector<std::string>& strings)
	{
		if (Enabled && IsFrench && strings.size() > FRENCH_STRING_INDEX && !strings[FRENCH_STRING_INDEX].empty())
			return strings[FRENCH_STRING_INDEX];

		return strings.at(ENGLISH_STRING_INDEX);
	}

	// Over the game

	static void InitializeBars()
	{
		static const auto HEALTH_COLORS = std::array<Vector4, RendererHudBar::COLOR_COUNT>
		{
			Vector4(0.32f, 0.0f, 0.0f, 1.0f),
			Vector4(0.0f, 0.32f, 0.0f, 1.0f),
			Vector4(0.3f, 0.32f, 0.0f, 1.0f),
			Vector4(0.32f, 0.0f, 0.0f, 1.0f),
			Vector4(0.0f, 0.32f, 0.0f, 1.0f)
		};

		static const auto STAMINA_COLORS = std::array<Vector4, RendererHudBar::COLOR_COUNT>
		{
			Vector4(0.3f, 0.02f, 0.0f, 1.0f),
			Vector4(0.55f, 0.45f, 0.02f, 1.0f),
			Vector4(0.95f, 0.45f, 0.09f, 1.0f),
			Vector4(0.3f, 0.02f, 0.0f, 1.0f),
			Vector4(0.55f, 0.45f, 0.02f, 1.0f)
		};

		constexpr auto BAR_SIZE	   = Vector2(150.0f, 8.0f);
		constexpr auto BOSS_BAR_SIZE = Vector2(300.0f, 8.0f);

		// The second position is for a screen that is taller than wide, below the bars TombEngine has there.
		constexpr auto CENTER_X = DISPLAY_SPACE_RES.x * 0.5f;
		StatusBars.Freeze	= g_Renderer.CreateHudBar(Vector2(20.0f, 44.0f), Vector2(CENTER_X, 130.0f), BAR_SIZE, STAMINA_COLORS);
		StatusBars.AntiGrav = g_Renderer.CreateHudBar(Vector2(20.0f, 56.0f), Vector2(CENTER_X, 150.0f), BAR_SIZE, HEALTH_COLORS);
		StatusBars.Boss		= g_Renderer.CreateHudBar(Vector2(240.0f, 32.0f), Vector2(CENTER_X, 110.0f), BOSS_BAR_SIZE, HEALTH_COLORS);
	}

	void ShowSecondsLeft(const ItemInfo& item)
	{
		if (Enabled && (item.ObjectNumber < ID_SWITCH_TYPE1 || item.ObjectNumber > ID_SWITCH_TYPE16))
			NextSecondsLeft = item.Timer / FPS;
	}

	void UpdateSecondsLeft()
	{
		SecondsLeft = NextSecondsLeft;
		NextSecondsLeft = NO_VALUE;
	}

	static void DrawBars()
	{
		if (StatusBars.Boss == nullptr)
			InitializeBars();

		if (AntiGravTimer > 0)
			g_Renderer.DrawBar(AntiGravTimer / (float)ANTIGRAV_FRAME_COUNT, *StatusBars.AntiGrav, ID_SFX_BAR_TEXTURE, 0, false);

		if (FreezeTimer > 0)
			g_Renderer.DrawBar(std::min(FreezeTimer / (float)FREEZE_BAR_FRAME_COUNT, 1.0f), *StatusBars.Freeze, ID_AIR_BAR_TEXTURE, 0, false);

		if (BossItemNumber != NO_VALUE)
		{
			const auto& boss = g_Level.Items[BossItemNumber];
			if (boss.HitPoints > 0)
				g_Renderer.DrawBar(boss.HitPoints / (float)Objects[boss.ObjectNumber].HitPoints, *StatusBars.Boss, ID_HEALTH_BAR_TEXTURE, 0, false);
		}
	}

	// The rounds left, or the power the next shot has.
	static void DrawAmmo()
	{
		struct Power
		{
			LaraWeaponType WeaponType = LaraWeaponType::None;
			const char*	   StringKey  = nullptr;
			Color		   TextColor  = {};
		};

		static const auto POWERS = std::vector<Power>
		{
			{ LaraWeaponType::Revolver,		  "teleport_ammo", Color(153 / 255.0f, 7 / 255.0f, 186 / 255.0f) },
			{ LaraWeaponType::Shotgun,		  "stop_ammo",	   Color(2 / 255.0f, 37 / 255.0f, 179 / 255.0f) },
			{ LaraWeaponType::RocketLauncher, "antigrav_ammo", Color(28 / 255.0f, 242 / 255.0f, 24 / 255.0f) },
			{ LaraWeaponType::Uzi,			  "ice_ammo",	   Color(7 / 255.0f, 215 / 255.0f, 247 / 255.0f) },
			{ LaraWeaponType::Crossbow,		  "flame_ammo",	   Color(242 / 255.0f, 161 / 255.0f, 22 / 255.0f) }
		};

		auto& player = GetLaraInfo(*LaraItem);
		if (player.Control.HandStatus != HandStatus::WeaponReady)
			return;

		auto weaponType = player.Control.Weapon.GunType;
		const auto& ammo = GetAmmo(player, weaponType);

		auto text = ammo.HasInfinite() ? std::string(g_GameFlow->GetString("unlimited_ammo")) : std::to_string(ammo.GetCount());
		auto color = Color(1.0f, 1.0f, 1.0f);

		if (IsFreeShot(*LaraItem))
		{
			for (const auto& power : POWERS)
			{
				if (power.WeaponType != weaponType)
					continue;

				text = g_GameFlow->GetString(power.StringKey);
				color = power.TextColor;
			}
		}

		// Letters outside ASCII take more than one byte.
		int length = (int)std::count_if(text.begin(), text.end(), [](char byte) { return ((byte & 0xC0) != 0x80); });
		text.insert(0, std::max(AMMO_TEXT_LENGTH - length, 0), ' ');

		g_Renderer.AddString(text, Vector2(600.0f, 550.0f), color, 1.0f, 0);
	}

	void DrawHud(bool canDrawBars)
	{
		if (!Enabled || CurrentLevel == 0)
			return;

		if (canDrawBars)
			DrawBars();

		DrawAmmo();

		if (SecondsLeft != NO_VALUE)
			g_Renderer.AddString(std::to_string(SecondsLeft), Vector2(400.0f, 32.0f), Color(1.0f, 1.0f, 1.0f), 1.0f, (int)PrintStringFlags::Center);
	}

	// Inventory

	char OnlyAmmoType = 0;

	void InitializeInventory()
	{
		InventoryObjectTable[INV_OBJECT_COMPASS].Scale1 = 1.0f;

		for (int index : { INV_OBJECT_LOAD_FLOPPY, INV_OBJECT_SAVE_FLOPPY })
		{
			InventoryObjectTable[index].YOffset = -1;
			InventoryObjectTable[index].Scale1 = 0.1f;
		}

		// Neither takes the laser sight here.
		for (int index : { INV_OBJECT_PISTOLS, INV_OBJECT_CROSSBOW })
			InventoryObjectTable[index].Options &= ~OPT_COMBINABLE;
	}

	void DrawCompass(const ItemInfo& laraItem)
	{
		constexpr auto POS_2D = Vector2(130.0f, 380.0f);

		g_Gui.CompassNeedleAngle = laraItem.Pose.Orientation.y;
		g_Renderer.DrawObjectIn2DSpace(ID_COMPASS_ITEM, POS_2D, EulerAngles::Identity, InventoryObjectTable[INV_OBJECT_COMPASS].Scale1);
	}

	// Screens of their own

	// Shows a screen over the last picture of the game until it is done. Returns false if the game is closing.
	static bool RunScreen(InventoryMode mode, const std::function<bool()>& update)
	{
		g_Renderer.DumpGameScene(SceneRenderMode::NoHud, g_GameFlow->GetSettings()->UI.MenuBackgroundBlur);
		g_Gui.SetInventoryMode(mode);
		g_Gui.SetSelectedOption(0);
		g_Synchronizer.Init();

		bool isDone = false;
		while (!isDone && !ThreadEnded)
		{
			g_Synchronizer.Sync();

			bool isUpdated = false;
			while (!isDone && g_Synchronizer.Synced())
			{
				g_Renderer.PrepareScene();
				ApplyPendingWindowResize();
				SetRelativeMouseMode(false);

				g_Gui.UpdateInput();
				isDone = update();

				g_Synchronizer.Step();
				isUpdated = true;
			}

			if (!isDone && (isUpdated || g_Configuration.EnableHighFramerate))
			{
				g_Renderer.RenderInventory();
				g_Renderer.Lock();

				if (!g_Configuration.EnableHighFramerate)
					g_Renderer.Synchronize();
			}
		}

		g_Gui.SetInventoryMode(InventoryMode::None);
		ResetClock = true;
		return isDone;
	}

	// Back to a save or to the title, instead of straight to the title.
	static GameStatus RunGameOver()
	{
		StopAllSounds();
		StopRumble();
		SaveGame::LoadHeaders();

		while (true)
		{
			auto choice = GameOverOption::LoadGame;
			bool isDone = RunScreen(InventoryMode::GameOver, [&choice]()
			{
				int option = g_Gui.GetLoopedSelectedOption(g_Gui.GetSelectedOption(), (int)GameOverOption::Count - 1, true);
				g_Gui.SetSelectedOption(option);
				choice = (GameOverOption)option;

				// On release, so that the load menu doesn't take the same press.
				if (!g_Gui.GuiIsSelected(false))
					return false;

				if (choice == GameOverOption::LoadGame && !SaveGame::IsLoadGamePossible())
				{
					SayNo();
					return false;
				}

				return true;
			});

			if (!isDone)
				return GameStatus::Normal;

			if (choice == GameOverOption::ExitToTitle)
				return GameStatus::ExitToTitle;

			SoundEffect(SFX_TR4_MENU_CHOOSE, nullptr, SoundEnvironment::Always);
			SaveGame::LoadHeaders();
			g_Gui.SetInventoryMode(InventoryMode::Load);
			if (g_Gui.CallInventory(LaraItem, false))
				return GameStatus::LoadGame;
		}
	}

	// The statistics with the closing music, then the title.
	static GameStatus RunLevelEnd()
	{
		PlaySoundTrack("001", SoundTrackType::OneShot);

		if (!RunScreen(InventoryMode::Statistics, []() { return (g_Gui.GuiIsSelected() || g_Gui.GuiIsDeselected()); }))
			return GameStatus::Normal;

		SoundEffect(SFX_TR4_MENU_SELECT, nullptr, SoundEnvironment::Always);
		NextLevel = 0;
		return GameStatus::ExitToTitle;
	}

	static bool IsGameOver()
	{
		return (Lara.Control.Count.Death > GAME_OVER_FRAME_COUNT);
	}

	bool HasEndScreen()
	{
		return (Enabled && (IsGameOver() || NextLevel > 0));
	}

	GameStatus RunEndScreen()
	{
		return (IsGameOver() ? RunGameOver() : RunLevelEnd());
	}

	void DrawGameOverMenu()
	{
		const auto& settings = g_GameFlow->GetSettings()->UI;
		int selectedOption = g_Gui.GetSelectedOption();

		auto addLine = [](const char* key, float y, const Color& color, bool isSelected)
		{
			g_Renderer.AddString(g_GameFlow->GetString(key), Vector2(400.0f, y), color, 1.0f, CENTER_FLAGS | (isSelected ? (int)PrintStringFlags::Blink : 0));
		};

		addLine("game_over", 25.0f, settings.HeaderTextColor, false);
		addLine(STRING_LOAD_GAME, 305.0f, settings.PlainTextColor, selectedOption == (int)GameOverOption::LoadGame);
		addLine(STRING_EXIT_TO_TITLE, 335.0f, settings.PlainTextColor, selectedOption == (int)GameOverOption::ExitToTitle);
	}

	// Language menu

	void OpenLanguageMenu()
	{
		IsFrenchSelected = IsFrench;
		g_Gui.SetMenuToDisplay(Menu::Language);
		g_Gui.SetSelectedOption(0);
	}

	void HandleLanguageMenu()
	{
		int option = g_Gui.GetSelectedOption();

		if (g_Gui.GuiIsDeselected())
		{
			SoundEffect(SFX_TR4_MENU_SELECT, nullptr, SoundEnvironment::Always);
			g_Gui.SetSelectedOption((int)LanguageMenuOption::Cancel);
			return;
		}

		if (option == (int)LanguageMenuOption::Language && (g_Gui.GuiIsPulsed(In::MenuLeft) || g_Gui.GuiIsPulsed(In::MenuRight)))
		{
			SoundEffect(SFX_TR4_MENU_CHOOSE, nullptr, SoundEnvironment::Always);
			IsFrenchSelected = !IsFrenchSelected;
		}

		option = g_Gui.GetLoopedSelectedOption(option, (int)LanguageMenuOption::Count - 1, true);
		g_Gui.SetSelectedOption(option);

		if (!g_Gui.GuiIsSelected())
			return;

		SoundEffect(SFX_TR4_MENU_SELECT, nullptr, SoundEnvironment::Always);
		if (option == (int)LanguageMenuOption::Language)
			return;

		if (option == (int)LanguageMenuOption::Apply)
			SetLanguage(IsFrenchSelected);

		g_Gui.SetMenuToDisplay(Menu::Options);
		g_Gui.SetSelectedOption(LANGUAGE_OPTION);
	}

	void DrawLanguageOption(int y)
	{
		int flags = CENTER_FLAGS | ((g_Gui.GetSelectedOption() == LANGUAGE_OPTION) ? (int)PrintStringFlags::Blink : 0);
		g_Renderer.AddString(g_GameFlow->GetString("language_option"), Vector2(400.0f, y), g_GameFlow->GetSettings()->UI.PlainTextColor, 1.0f, flags);
	}

	void DrawLanguageMenu()
	{
		const auto& settings = g_GameFlow->GetSettings()->UI;
		int selectedOption = g_Gui.GetSelectedOption();

		auto addText = [](const char* key, float x, float y, const Color& color, int flags, bool isSelected)
		{
			g_Renderer.AddString(g_GameFlow->GetString(key), Vector2(x, y), color, 1.0f, flags | (isSelected ? (int)PrintStringFlags::Blink : 0));
		};

		auto addLanguage = [&](const char* key, float x, bool isChosen)
		{
			addText(key, x, LINE_SPACING * 2, isChosen ? settings.PlainTextColor : settings.HeaderTextColor, (int)PrintStringFlags::Outline,
					isChosen && selectedOption == (int)LanguageMenuOption::Language);
		};

		addText("language", 400.0f, LINE_SPACING, settings.OptionTextColor, CENTER_FLAGS, false);
		addLanguage("english", 200.0f, !IsFrenchSelected);
		addLanguage("french", 500.0f, IsFrenchSelected);
		addText(STRING_APPLY, 400.0f, LINE_SPACING * 3, settings.HeaderTextColor, CENTER_FLAGS, selectedOption == (int)LanguageMenuOption::Apply);
		addText(STRING_CANCEL, 400.0f, LINE_SPACING * 4, settings.HeaderTextColor, CENTER_FLAGS, selectedOption == (int)LanguageMenuOption::Cancel);
	}

	// Music

	// The author chose which numbered tracks loop, and gave one a number that its file name doesn't have.
	void InitializeTracks(int& secretTrackIndex)
	{
		constexpr auto SECRET_TRACK		= 5;
		constexpr auto FINAL_BOSS_TRACK = 113;

		if (!Enabled)
			return;

		for (auto& [index, track] : SoundTracks)
		{
			bool isLooping = (index == 102 || index == 107 || index == 111 || index == 112);
			track.Mode = isLooping ? SoundTrackType::BGM : SoundTrackType::OneShot;
		}

		auto finalBossTrack = SoundTrackInfo{};
		finalBossTrack.Name = "Free (Orchestral Mix)";
		SoundTracks.insert_or_assign(FINAL_BOSS_TRACK, finalBossTrack);

		secretTrackIndex = SECRET_TRACK;
	}

	// The background music is silent while another track plays.
	float GetBackgroundMusicDamp(float damp)
	{
		return (Enabled ? 0.0f : damp);
	}

	// The title's music plays once.
	SoundTrackType GetAmbientTrackType(bool isTitle)
	{
		return ((Enabled && isTitle) ? SoundTrackType::OneShot : SoundTrackType::BGM);
	}
}
