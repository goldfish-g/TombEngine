#include "framework.h"
#include "Game/ArmsRace/ArmsRace.h"

// Arms Race (level 3457 on TRCustoms), by JesseG (wolfcheese): how the level looks.
// Adapted from https://github.com/wolfcheese/ArmsRace, published there in 2022 without a licence file; used
// here with credit. Runs only for a game whose scripts turn it on (see ArmsRace.h).

#include "Game/camera.h"
#include "Game/items.h"
#include "Game/Lara/lara.h"
#include "Game/room.h"
#include "Game/Setup.h"
#include "Specific/level.h"

namespace TEN::ArmsRace
{
	// 1.0.0 drew the author's statics with this colour, half of the neutral one, whatever the level gave them.
	constexpr auto STATIC_COLOR			   = 0.25f;
	constexpr auto SHATTERING_STATIC	   = 50;
	constexpr auto SHADOW_LIGHT_INTENSITY  = 0.5f;

	// Statics and blocks which show through the outer walls of the building.
	constexpr auto STAIRS_STATIC   = 104;
	constexpr auto BOOKCASE_STATIC = 109;

	// Rooms of the first area, seen from two of them without the rest of the level, and the courtyard, from
	// which the rooms around it are drawn even where no door leads to them.
	constexpr auto COURTYARD_ROOM = 115;
	static const auto COURTYARD_VIEW = std::vector<int>{ 3, 4, 8, 10, 14, 18, 26, 27, 28, 69, 70 };
	static const auto NO_ROOMS		 = std::vector<int>{};

	static float GetPickupScale(GAME_OBJECT_ID objectID)
	{
		switch (objectID)
		{
		case ID_SHOTGUN_AMMO1_ITEM:
		case ID_ROCKET_LAUNCHER_AMMO_ITEM:
		case ID_UZI_AMMO_ITEM:
			return 1.5f;

		case ID_CROSSBOW_AMMO3_ITEM:
		case ID_REVOLVER_AMMO_ITEM:
			return 3.0f;

		default:
			return 1.0f;
		}
	}

	// Once a level is loaded, before the renderer takes over its data.
	void InitializeLevel()
	{
		if (!Enabled)
			return;

		for (auto& room : g_Level.Rooms)
		{
			for (auto& light : room.lights)
				light.castShadows = (light.intensity >= SHADOW_LIGHT_INTENSITY);

			for (auto& staticObj : room.mesh)
			{
				staticObj.Color = Vector4(STATIC_COLOR, STATIC_COLOR, STATIC_COLOR, 1.0f);
				staticObj.Dirty = true;
				Statics[staticObj.Slot].shatterType = (staticObj.Slot == SHATTERING_STATIC) ? ShatterType::Fragment : ShatterType::None;
			}
		}

		for (auto& item : g_Level.Items)
		{
			float scale = GetPickupScale(item.ObjectNumber);
			if (scale == 1.0f)
				continue;

			for (auto& mutator : item.Model.Mutators)
				mutator.Scale = Vector3(scale);
		}
	}

	static bool IsPlayerOutside()
	{
		return ((g_Level.Rooms[LaraItem->RoomNumber].flags & ENV_FLAG_WIND) != 0);
	}

	bool IsItemHidden(const ItemInfo& item)
	{
		return (Enabled && item.ObjectNumber == ID_PUSHABLE_OBJECT5 && IsPlayerOutside());
	}

	bool IsStaticHidden(int slot)
	{
		return (Enabled && (slot == STAIRS_STATIC || slot == BOOKCASE_STATIC) && IsPlayerOutside());
	}

	bool IsRoomHidden(int cameraRoomNumber, int roomNumber)
	{
		if (!Enabled || cameraRoomNumber < 166 || cameraRoomNumber > 167)
			return false;

		return ((roomNumber < 164 || roomNumber > 169) && roomNumber != 84);
	}

	const std::vector<int>& GetExtraRooms(int cameraRoomNumber)
	{
		return ((Enabled && cameraRoomNumber == COURTYARD_ROOM) ? COURTYARD_VIEW : NO_ROOMS);
	}

	// The room shader bends what is on the other side of a water surface, which the author took out. It
	// does so where a room's water differs from the camera's.
	bool IsWaterDrawn(int roomFlags)
	{
		int flags = Enabled ? g_Level.Rooms[Camera.pos.RoomNumber].flags : roomFlags;
		return ((flags & ENV_FLAG_WATER) != 0);
	}
}
