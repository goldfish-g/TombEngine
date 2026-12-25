#include "framework.h"
#include "Game/ArmsRace/ArmsRace.h"

// Arms Race (level 3457 on TRCustoms), by JesseG (wolfcheese): what the player picks up and how they move.
// Adapted from https://github.com/wolfcheese/ArmsRace, published there in 2022 without a licence file; used
// here with credit. Runs only for a game whose scripts turn it on (see ArmsRace.h).

#include "Game/collision/collide_item.h"
#include "Game/collision/collide_room.h"
#include "Game/collision/floordata.h"
#include "Game/collision/Point.h"
#include "Game/effects/weather.h"
#include "Game/items.h"
#include "Game/Lara/lara.h"
#include "Game/Lara/lara_climb.h"
#include "Game/Lara/lara_fire.h"
#include "Game/Lara/lara_helpers.h"
#include "Game/pickup/pickup_ammo.h"
#include "Game/room.h"
#include "Game/Setup.h"
#include "Sound/sound.h"
#include "Specific/level.h"

using namespace TEN::Animation;
using namespace TEN::Collision::Point;
using namespace TEN::Collision::Room;
using namespace TEN::Effects::Environment;

namespace TEN::ArmsRace
{
	// Animations the level adds to the player's.
	constexpr auto PLAYER_ANIM_NEW_WEAPON		   = 564;
	constexpr auto PLAYER_ANIM_LADDER_TO_MONKEY	   = 566;

	constexpr auto NEW_WEAPON_TRACK = "026";

	// Pickups

	int GetAmmoPickupCount(GAME_OBJECT_ID objectID, int count)
	{
		if (!Enabled)
			return count;

		switch (objectID)
		{
		case ID_UZI_AMMO_ITEM:
			return 40;

		case ID_SHOTGUN_AMMO1_ITEM:
		case ID_REVOLVER_AMMO_ITEM:
			return 6;

		case ID_CROSSBOW_AMMO3_ITEM:
			return 3;

		case ID_ROCKET_LAUNCHER_AMMO_ITEM:
			return 1;

		// Each weapon has only one kind of ammo.
		case ID_PISTOLS_AMMO_ITEM:
		case ID_SHOTGUN_AMMO2_ITEM:
		case ID_CROSSBOW_AMMO1_ITEM:
		case ID_CROSSBOW_AMMO2_ITEM:
			return 0;

		default:
			return count;
		}
	}

	// The player holds up a weapon they didn't have, in the light of its power. It comes with ammo.
	void HandleWeaponPickup(LaraInfo& player, LaraWeaponType weaponType, GAME_OBJECT_ID ammoID, bool isNew)
	{
		if (!Enabled)
			return;

		if (isNew)
		{
			if (weaponType == LaraWeaponType::Crossbow)
				player.Weapons[(int)weaponType].SelectedAmmo = WeaponAmmoType::Ammo3;

			PlaySoundTrack(NEW_WEAPON_TRACK, SoundTrackType::OneShot);
			SetAnimation(*LaraItem, PLAYER_ANIM_NEW_WEAPON);
			LaraItem->Model.MeshIndex[LM_RHAND] = Objects[GetWeaponObjectMeshID(*LaraItem, weaponType)].meshIndex + LM_RHAND;

			switch (weaponType)
			{
			case LaraWeaponType::Revolver:
				Weather.Flash(153, 7, 186, FLASH_SPEED);
				break;

			case LaraWeaponType::Uzi:
				Weather.Flash(7, 215, 247, FLASH_SPEED);
				break;

			case LaraWeaponType::Crossbow:
				Weather.Flash(242, 161, 22, FLASH_SPEED);
				break;

			case LaraWeaponType::RocketLauncher:
				Weather.Flash(28, 242, 24, FLASH_SPEED);
				break;

			case LaraWeaponType::Shotgun:
				Weather.Flash(2, 37, 179, FLASH_SPEED);
				break;

			default:
				break;
			}
		}

		TryAddingAmmo(player, ammoID, std::nullopt);
	}

	// Movement

	// The crouch key steps back from the sight, it doesn't crouch.
	bool IsAimingWithLasersight(const ItemInfo& laraItem)
	{
		return (Enabled && GetLaraInfo(laraItem).Control.Look.IsUsingLasersight);
	}

	// Pulled up onto a slope, the player stands too close to the edge to slide.
	void PushOntoSlope(ItemInfo& laraItem)
	{
		if (!Enabled || laraItem.Animation.AnimNumber != LA_VAULT_TO_STAND_3_STEPS_END)
			return;

		laraItem.Pose.Position.x += (int)(phd_sin(laraItem.Pose.Orientation.y) * CLICK(1));
		laraItem.Pose.Position.z += (int)(phd_cos(laraItem.Pose.Orientation.y) * CLICK(1));
	}

	// A flipped room has its walls iced over, which can't be climbed.
	static bool IsRoomIced(const ItemInfo& item)
	{
		int flipNumber = g_Level.Rooms[item.RoomNumber].flipNumber;
		return (flipNumber != NO_VALUE && FlipStats[flipNumber]);
	}

	// From the lower end of a ladder to a monkey swing behind the player.
	bool TryLadderToMonkeySwing(ItemInfo& item)
	{
		if (!Enabled || IsRoomIced(item))
			return false;

		int x = item.Pose.Position.x + (int)(phd_sin(item.Pose.Orientation.y) * CLICK(1));
		int z = item.Pose.Position.z + (int)(phd_cos(item.Pose.Orientation.y) * CLICK(1));

		auto pointColl = GetPointCollision(Vector3i(x, item.Pose.Position.y + CLICK(1), z), item.RoomNumber);
		if (!pointColl.GetBottomSector().Flags.Monkeyswing)
			return false;

		if (pointColl.GetSector().GetSurfaceHeight(x, z, false) > (item.Pose.Position.y - CLICK(1)))
			return false;

		item.Pose.Position.x = x;
		item.Pose.Position.z = z;
		item.Animation.ActiveState =
		item.Animation.TargetState = LS_MONKEY_IDLE;

		if (item.Animation.AnimNumber != PLAYER_ANIM_LADDER_TO_MONKEY)
		{
			item.Animation.AnimNumber = PLAYER_ANIM_LADDER_TO_MONKEY;
			item.Animation.FrameNumber = 0;
		}

		return true;
	}

	// From a monkey swing to a ladder in front of the player.
	bool TryMonkeySwingToLadder(ItemInfo& item, CollisionInfo& coll)
	{
		if (!Enabled || IsRoomIced(item))
			return false;

		int x = item.Pose.Position.x + (int)(phd_sin(item.Pose.Orientation.y) * CLICK(2));
		int z = item.Pose.Position.z + (int)(phd_cos(item.Pose.Orientation.y) * CLICK(2));

		short roomNumber = item.RoomNumber;
		auto* sector = GetFloor(x, item.Pose.Position.y, z, &roomNumber);

		int direction = 1 << (GetQuadrant(item.Pose.Orientation.y + ANGLE(180.0f)) + 8);
		if (sector == nullptr || !(GetClimbFlags(sector) & direction))
			return false;

		SnapItemToLedge(&item, &coll, item.Pose.Orientation.y);
		item.Animation.TargetState = LS_KICK;
		return true;
	}
}
