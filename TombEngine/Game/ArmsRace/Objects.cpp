#include "framework.h"
#include "Game/ArmsRace/ArmsRace.h"

// Arms Race (level 3457 on TRCustoms), by JesseG (wolfcheese): the nodes, fires, traps and platforms.
// Adapted from https://github.com/wolfcheese/ArmsRace, published there in 2022 without a licence file; used
// here with credit. Runs only for a game whose scripts turn it on (see ArmsRace.h).

#include "Game/Animation/Animation.h"
#include "Game/collision/collide_item.h"
#include "Game/collision/collide_room.h"
#include "Game/collision/floordata.h"
#include "Game/collision/Point.h"
#include "Game/collision/sphere.h"
#include "Game/control/box.h"
#include "Game/control/control.h"
#include "Game/control/trigger.h"
#include "Game/effects/effects.h"
#include "Game/effects/item_fx.h"
#include "Game/effects/Light.h"
#include "Game/effects/weather.h"
#include "Game/items.h"
#include "Game/Lara/lara.h"
#include "Game/Lara/lara_helpers.h"
#include "Game/misc.h"
#include "Game/Setup.h"
#include "Objects/Generic/Object/BridgeObject.h"
#include "Objects/Generic/Object/generic_trapdoor.h"
#include "Objects/TR4/Object/tr4_senet.h"
#include "Renderer/Renderer.h"
#include "Scripting/Include/Flow/ScriptInterfaceFlowHandler.h"
#include "Sound/sound.h"
#include "Specific/level.h"

using namespace TEN::Animation;
using namespace TEN::Collision::Floordata;
using namespace TEN::Collision::Point;
using namespace TEN::Collision::Sphere;
using namespace TEN::Effects::Environment;
using namespace TEN::Effects::Items;
using namespace TEN::Entities::Generic;
using namespace TEN::Renderer;

namespace TEN::ArmsRace
{
	using TEN::Renderer::g_Renderer;

	// Nodes. ItemFlags[STATE_FLAG] counts the frames to the next pulse.

	constexpr auto NODE_DRAWN_FLAG			= 4;
	constexpr auto NODE_HIT_POINTS			= 1000;
	constexpr auto NODE_PULSE_FRAME_COUNT	= 64;

	void SetNodeDrawn(int itemNumber)
	{
		g_Level.Items[itemNumber].ItemFlags[NODE_DRAWN_FLAG] = 1;
	}

	static void InitializeNode(short itemNumber)
	{
		InitializeCreature(itemNumber);

		auto& item = g_Level.Items[itemNumber];
		if (item.TriggerFlags == NODE_TELEPORT)
			item.TriggerFlags = NODE_TELEPORT_ASLEEP;
	}

	static void PulseNode(ItemInfo& item)
	{
		int color = 0;
		int speed = 0;

		switch (item.TriggerFlags)
		{
		case NODE_TELEPORT_ASLEEP:
			color = 0xFFFFFF;
			speed = 4;
			break;

		case NODE_TELEPORT:
			color = 0x9907BA;
			speed = 8;
			break;

		case NODE_ANTIGRAV:
			color = 0x1CF218;
			speed = 2;
			break;

		default:
			return;
		}

		if (++item.ItemFlags[STATE_FLAG] < NODE_PULSE_FRAME_COUNT)
			return;

		SenetPieceExplosionEffect(&item, color, speed);
		item.ItemFlags[STATE_FLAG] = 0;
	}

	static void UseNode(const ItemInfo& item)
	{
		auto weaponType = Lara.Control.Weapon.GunType;

		switch (item.TriggerFlags)
		{
		case NODE_TELEPORT:
			if (weaponType == LaraWeaponType::Revolver)
			{
				LaraItem->Pose.Position =
				LaraItem->StartPose.Position = item.Pose.Position;
				ItemNewRoom(LaraItem->Index, item.RoomNumber);
				LaraItem->Location = RoomVector(item.RoomNumber, LaraItem->Pose.Position.y);
				LaraItem->DisableInterpolation = true;
				Weather.Flash(153, 7, 186, FLASH_SPEED);
			}
			break;

		case NODE_ICE:
		{
			// Ice walls, water and the like are the flipped rooms.
			bool isFrozen = IsRoomFlipped(item.RoomNumber);
			if (!isFrozen && weaponType == LaraWeaponType::Uzi)
			{
				DoFlipMap(GetFlipNumber(item.RoomNumber));
				Weather.Flash(7, 215, 247, FLASH_SPEED);
			}
			else if (isFrozen && weaponType == LaraWeaponType::Crossbow)
			{
				DoFlipMap(GetFlipNumber(item.RoomNumber));
				Weather.Flash(242, 161, 22, FLASH_SPEED);
			}
			break;
		}

		case NODE_ANTIGRAV:
			if (weaponType == LaraWeaponType::RocketLauncher)
			{
				AntiGravTimer = ANTIGRAV_FRAME_COUNT;
				Weather.Flash(28, 242, 24, FLASH_SPEED);
			}
			break;
		}
	}

	static void ControlNode(short itemNumber)
	{
		if (!CreatureActive(itemNumber))
			return;

		auto& item = g_Level.Items[itemNumber];

		if (item.ItemFlags[NODE_DRAWN_FLAG])
			PulseNode(item);
		item.ItemFlags[NODE_DRAWN_FLAG] = 0;

		if (item.HitStatus)
		{
			item.HitPoints = NODE_HIT_POINTS;
			UseNode(item);
		}

		AnimateItem(item);
	}

	static void CollideNode(short itemNumber, ItemInfo* laraItem, CollisionInfo* coll)
	{
		auto& item = g_Level.Items[itemNumber];
		if (item.TriggerFlags != NODE_TELEPORT_ASLEEP)
			return;

		if (!TestBoundsCollide(&item, laraItem, coll->Setup.Radius) || !HandleItemSphereCollision(item, *laraItem))
			return;

		bool isInWater = (laraItem->IsLara() && GetLaraInfo(*laraItem).Control.WaterStatus >= WaterStatus::TreadWater);
		if (!isInWater && !coll->Setup.EnableObjectPush)
			return;

		item.TriggerFlags = NODE_TELEPORT;
		SoundEffect(SFX_TR4_THUNDER_CRACK, nullptr, SoundEnvironment::Always);
		Weather.Flash(153, 7, 186, FLASH_SPEED);
	}

	// A hit only has to be noticed: nodes don't get hurt, burn or explode.
	static void HitNode(ItemInfo& target, ItemInfo& source, std::optional<GameVector> pos, int damage, bool isExplosive, int jointIndex)
	{
		DefaultItemHit(target, source, pos, 1, false, jointIndex);
	}

	// Fires. An emitter that is switched off, or put out with the uzis, stays out until a crossbow bolt lights it.

	static bool IsTriggerActive(ItemInfo& item)
	{
		// TriggerActive() also runs the item's timer, which the object's own control does again.
		int timer = item.Timer;
		bool isActive = TriggerActive(&item);
		item.Timer = timer;

		return isActive;
	}

	static void ControlFlame(short itemNumber, const std::function<void(short)>& control)
	{
		auto& item = g_Level.Items[itemNumber];

		if (item.ItemFlags[STATE_FLAG] >= 0 && IsTriggerActive(item))
		{
			control(itemNumber);
			return;
		}

		item.ItemFlags[STATE_FLAG] = -1;

		// Keeps it in the list of items the crossbow can aim at.
		if (!TriggerActive(&item))
			AddActiveItem(itemNumber);
	}

	// Laser puzzle: a beam leaves the emitter (OCB 999) and has to reach the target (OCB 998) by way of the
	// mirrors on the pushable objects.

	constexpr auto LASER_EMITTER	= 999;
	constexpr auto LASER_TARGET		= 998;
	constexpr auto LASER_STEP_COUNT = 200;

	static Vector3i GetLaserStep(short headingAngle, int distance)
	{
		if (headingAngle == ANGLE(0.0f))
			return Vector3i(0, 0, -distance);

		if (headingAngle == ANGLE(180.0f))
			return Vector3i(0, 0, distance);

		if (headingAngle == ANGLE(90.0f))
			return Vector3i(-distance, 0, 0);

		return Vector3i(distance, 0, 0);
	}

	static void DrawLaser(const Vector3i& origin, const Vector3i& target)
	{
		g_Renderer.AddLine3D(origin.ToVector3(), target.ToVector3(), Color(1.0f, 0.0f, 0.0f, 1.0f));
	}

	static void ControlLaserPuzzle(short itemNumber)
	{
		auto& item = g_Level.Items[itemNumber];
		auto mirrors = std::vector<const ItemInfo*>{};
		const ItemInfo* targetItem = nullptr;

		for (int otherItemNumber : g_Level.Rooms[item.RoomNumber].itemNumbers)
		{
			const auto& otherItem = g_Level.Items[otherItemNumber];
			if (otherItem.ObjectNumber == ID_PUSHABLE_OBJECT2)
				mirrors.push_back(&otherItem);
			else if (otherItem.ObjectNumber == ID_FLAME_EMITTER3 && otherItem.TriggerFlags == LASER_TARGET)
				targetItem = &otherItem;
		}

		short headingAngle = item.Pose.Orientation.y;
		auto origin = item.Pose.Position;
		auto pos = item.Pose.Position + GetLaserStep(headingAngle, CLICK(2)); // Out of the wall first.

		for (int i = 0; i < LASER_STEP_COUNT; i++)
		{
			pos += GetLaserStep(headingAngle, CLICK(1));

			if (targetItem != nullptr && pos.x == targetItem->Pose.Position.x && pos.z == targetItem->Pose.Position.z)
			{
				TestTriggers(&item, true);
				Weather.Flash(255, 0, 0, FLASH_SPEED);
				RemoveActiveItem(itemNumber);
			}

			bool isReflected = false;
			bool isBlocked = false;
			for (const auto* mirrorItem : mirrors)
			{
				if (pos.x != mirrorItem->Pose.Position.x || pos.z != mirrorItem->Pose.Position.z)
					continue;

				short relAngle = mirrorItem->Pose.Orientation.y - headingAngle;
				if (relAngle == ANGLE(-90.0f))
				{
					headingAngle += ANGLE(90.0f);
					isReflected = true;
				}
				else if (relAngle == ANGLE(0.0f))
				{
					headingAngle -= ANGLE(90.0f);
					isReflected = true;
				}
				else
				{
					isBlocked = true;
				}

				break;
			}

			if (isReflected)
			{
				DrawLaser(origin, pos);
				origin = pos;
				continue;
			}

			// The beam ends at the walls of its room.
			short roomNumber = item.RoomNumber;
			auto* floor = GetFloor(pos.x, pos.y, pos.z, &roomNumber);
			if (roomNumber != item.RoomNumber || isBlocked ||
				(pos.y - GetFloorHeight(floor, pos.x, pos.y, pos.z)) > CLICK(1))
			{
				DrawLaser(origin, pos);
				SpawnDynamicLight(pos.x, pos.y, pos.z, 8, 255, 0, 0);
				break;
			}
		}
	}

	static void ControlLaser(short itemNumber, const std::function<void(short)>& control)
	{
		auto& item = g_Level.Items[itemNumber];

		if (item.TriggerFlags == LASER_TARGET)
			return;

		if (item.TriggerFlags != LASER_EMITTER)
		{
			control(itemNumber);
			return;
		}

		if (TriggerActive(&item))
			ControlLaserPuzzle(itemNumber);
	}

	// Trapdoor that keeps opening and closing while it is triggered (OCB 999).

	constexpr auto LOOPING_TRAPDOOR				  = 999;
	constexpr auto LOOPING_TRAPDOOR_CLOSED_FRAMES = 20;

	static void ControlTrapdoor(short itemNumber, const std::function<void(short)>& control)
	{
		auto& item = g_Level.Items[itemNumber];

		if (item.TriggerFlags != LOOPING_TRAPDOOR)
		{
			control(itemNumber);
			return;
		}

		GetBridgeObject(item).Update(item);

		bool isActive = TriggerActive(&item);
		if (!isActive)
		{
			item.Status = ITEM_ACTIVE;

			if (item.Animation.ActiveState == 1)
				item.Animation.TargetState = 0;
		}

		AnimateItem(item);

		if (item.Animation.ActiveState == 1)
		{
			if (item.ItemFlags[2] || JustLoaded)
				OpenTrapDoor(itemNumber);

			if (isActive)
			{
				item.ItemFlags[STATE_FLAG] = 0;
				item.Animation.TargetState = 0;
			}
		}
		else if (item.Animation.ActiveState == 0)
		{
			if (!item.ItemFlags[2])
				CloseTrapDoor(itemNumber);

			if (isActive && ++item.ItemFlags[STATE_FLAG] >= LOOPING_TRAPDOOR_CLOSED_FRAMES)
			{
				item.ItemFlags[STATE_FLAG] = 0;
				item.Animation.TargetState = 1;
			}
		}
	}

	// Cogs are in the way while they turn, and can be walked through while time is stopped for them.

	static void CollideCog(short itemNumber, ItemInfo* laraItem, CollisionInfo* coll)
	{
		auto& item = g_Level.Items[itemNumber];

		if (item.Status == ITEM_INVISIBLE || !TestBoundsCollide(&item, laraItem, coll->Setup.Radius))
			return;

		if (!TriggerActive(&item) || item.AfterDeath < 0)
			return;

		DoBloodSplat(
			(GetRandomControl() & 0x3F) + laraItem->Pose.Position.x - 32,
			(GetRandomControl() & 0x1F) + item.Pose.Position.y - 16,
			(GetRandomControl() & 0x3F) + laraItem->Pose.Position.z - 32,
			(GetRandomControl() & 3) + 2,
			Random::GenerateAngle(),
			laraItem->RoomNumber);

		DoDamage(laraItem, 10);
		ItemPushItem(&item, laraItem, coll, false, 0);
	}

	// Cables kill who touches them, not who comes near, and can't be walked through.
	void CollideElectricWires(ItemInfo& item)
	{
		constexpr auto RADIUS = CLICK(0.25f);

		auto collObjects = GetCollidedObjects(item, true, false, BLOCK(2), ObjectCollectionMode::Items);
		for (auto* itemPtr : collObjects.Items)
		{
			if (itemPtr->ObjectNumber == ID_LARA_DOUBLE || (!itemPtr->IsLara() && !Objects[itemPtr->ObjectNumber].intelligent))
				continue;

			if (!TestBoundsCollide(&item, itemPtr, RADIUS))
				continue;

			auto coll = CollisionInfo{};
			coll.Setup.Radius = RADIUS;
			coll.Setup.UpperCeilingBound = MAX_HEIGHT;
			coll.Setup.PrevPosition = item.Pose.Position;
			coll.Setup.EnableObjectPush = true;
			ItemPushItem(&item, itemPtr, &coll, false, 0);

			if (itemPtr->IsLara())
				ItemBlueElectricBurn(itemPtr, 2 * FPS);

			DoDamage(itemPtr, INT_MAX);
		}
	}

	// Two-block platform that also works as a floor switch, for Lara and for a skeleton in the same room.

	constexpr auto PLATFORM_SKELETON_FLAG = 6;
	constexpr auto PLATFORM_DEPTH		  = CLICK(0.5f);
	constexpr auto PLATFORM_VELOCITY	  = 4;

	bool IsPlatformSwitch(const ItemInfo& item)
	{
		return (Enabled && item.ObjectNumber == ID_TWOBLOCK_PLATFORM);
	}

	bool TriggerPlatformSwitch(ItemInfo& item)
	{
		if (item.ItemFlags[STATE_FLAG] != 0 &&
			(item.Pose.Position.y < (item.ItemFlags[0] + 12) || item.Pose.Position.y > (item.ItemFlags[0] + 15)))
		{
			return false;
		}

		item.ItemFlags[STATE_FLAG] = 1;
		return true;
	}

	static void InitializePlatformSwitch(ItemInfo& item)
	{
		item.ItemFlags[PLATFORM_SKELETON_FLAG] = NO_VALUE;

		for (int itemNumber : FindAllItems(ID_SKELETON))
		{
			if (g_Level.Items[itemNumber].RoomNumber != item.RoomNumber)
				continue;

			item.ItemFlags[PLATFORM_SKELETON_FLAG] = itemNumber;
			break;
		}
	}

	static void ControlPlatformSwitch(short itemNumber, const std::function<void(short)>& control)
	{
		auto& item = g_Level.Items[itemNumber];

		if (item.TriggerFlags || !IsTriggerActive(item))
		{
			control(itemNumber);
			return;
		}

		TriggerActive(&item);

		bool isLaraOnPlatform = false;
		bool isPressed = false;

		if (GetBridgeItemIntersect(item, LaraItem->Pose.Position, false).has_value() &&
			LaraItem->Pose.Position.y <= (item.Pose.Position.y + CLICK(1 / 8.0f)))
		{
			isLaraOnPlatform = true;
			isPressed = (item.Pose.Position.y < (LaraItem->Pose.Position.y + 1));
		}

		if (!isPressed && item.ItemFlags[PLATFORM_SKELETON_FLAG] != NO_VALUE)
		{
			const auto& skeletonPos = g_Level.Items[item.ItemFlags[PLATFORM_SKELETON_FLAG]].Pose.Position;
			isPressed = GetBridgeItemIntersect(item, Vector3i(skeletonPos.x, item.Pose.Position.y, skeletonPos.z), false).has_value();
		}

		item.ItemFlags[1] = isPressed ? 1 : -1;

		if (!isLaraOnPlatform)
			TestTriggers(&item, false);

		if (item.ItemFlags[1] < 0)
		{
			if (item.Pose.Position.y <= item.ItemFlags[0])
			{
				item.ItemFlags[1] = 1;
			}
			else
			{
				SoundEffect(SFX_TR4_RAISING_BLOCK_2, &item.Pose);
				item.Pose.Position.y -= PLATFORM_VELOCITY;
			}
		}
		else
		{
			if (item.Pose.Position.y >= (item.ItemFlags[0] + PLATFORM_DEPTH))
			{
				item.ItemFlags[1] = -1;
			}
			else
			{
				SoundEffect(SFX_TR4_RAISING_BLOCK_2, &item.Pose);
				item.Pose.Position.y += PLATFORM_VELOCITY;
			}
		}

		GetBridgeObject(item).Update(item);
	}

	// Ball puzzle (OCB 1): the ball rolls down slopes along the Z axis, is lifted by the fans (ID_ANIMATING8, whose
	// OCB is their strength) and goes back to where it started when it has come to rest.

	constexpr auto PUZZLE_BALL				  = 1;
	constexpr auto PUZZLE_BALL_START_ROOM	  = 4;
	constexpr auto PUZZLE_BALL_RADIUS		  = CLICK(2);
	constexpr auto PUZZLE_BALL_VELOCITY_MAX	  = 64;
	constexpr auto PUZZLE_BALL_ACCEL		  = 2;
	constexpr auto PUZZLE_BALL_REST_FRAMES	  = 60;
	constexpr auto PUZZLE_BALL_FAN_HEIGHT_MAX = CLICK(10);

	static int GetFanStrength(const ItemInfo& ballItem)
	{
		const auto& ballPos = ballItem.Pose.Position;

		for (int itemNumber : FindAllItems(ID_ANIMATING8))
		{
			auto& fanItem = g_Level.Items[itemNumber];
			const auto& fanPos = fanItem.Pose.Position;

			if (ballPos.y > fanPos.y || (fanPos.y - ballPos.y) >= PUZZLE_BALL_FAN_HEIGHT_MAX ||
				abs(ballPos.x - fanPos.x) >= CLICK(1) || abs(ballPos.z - fanPos.z) >= CLICK(1))
			{
				continue;
			}

			if (TriggerActive(&fanItem))
				return std::max<int>(fanItem.TriggerFlags, 1);
		}

		return 0;
	}

	static bool IsPuzzleBallBlocked(const ItemInfo& item, int zOffset)
	{
		auto pos = item.Pose.Position + Vector3i(0, 0, zOffset);
		short roomNumber = item.RoomNumber;
		auto* floor = GetFloor(pos.x, pos.y, pos.z, &roomNumber);

		return (floor->IsWall(pos.x, pos.z) ||
				(pos.y - GetFloorHeight(floor, pos.x, pos.y, pos.z)) > CLICK(1) ||
				(GetCeiling(floor, pos.x, pos.y, pos.z) - pos.y) > CLICK(1));
	}

	static void ControlPuzzleBall(short itemNumber)
	{
		auto& item = g_Level.Items[itemNumber];
		auto& pos = item.Pose.Position;
		auto& fallVel = item.Animation.Velocity.y;
		auto& rollVel = item.ItemFlags[1];
		auto& rollDirection = item.ItemFlags[2];
		auto& restFrameCount = item.ItemFlags[3];

		item.Location = RoomVector(item.RoomNumber, pos.y);

		int fanStrength = GetFanStrength(item);

		short roomNumber = item.RoomNumber;
		auto* floor = GetFloor(pos.x, pos.y, pos.z, &roomNumber);
		float slope = floor->GetSurfaceNormal(pos.x, pos.z, true).z;
		int floorHeight = GetFloorHeight(floor, pos.x, pos.y, pos.z);
		int ceilingHeight = GetCeiling(floor, pos.x, pos.y, pos.z);

		// Fall, or rise above a fan.
		bool isAirborne = (floorHeight > (pos.y + PUZZLE_BALL_RADIUS));
		if (item.Animation.IsAirborne && !isAirborne)
			SoundEffect(SFX_TR4_BOULDER_FALL, &item.Pose);
		item.Animation.IsAirborne = isAirborne;

		if (isAirborne || (fanStrength > 0 && fallVel == 0.0f))
		{
			float gravity = g_GameFlow->GetSettings()->Physics.Gravity;
			fallVel += (fanStrength > 0) ? -(gravity * fanStrength) : gravity;

			if (abs(ceilingHeight - pos.y) < PUZZLE_BALL_RADIUS)
			{
				pos.y = ceilingHeight + PUZZLE_BALL_RADIUS;
				fallVel = std::max(fallVel, 0.0f);
			}
		}
		else
		{
			fallVel = 0.0f;
			if (abs(pos.y - floorHeight) < PUZZLE_BALL_RADIUS)
				pos.y = floorHeight - PUZZLE_BALL_RADIUS;

			TestTriggers(pos.x, pos.y, pos.z, item.RoomNumber, true);
		}

		pos.y += fallVel;
		pos.z += rollVel;
		UpdateItemRoom(itemNumber);

		// Roll.
		if (rollVel != 0)
		{
			int direction = (rollVel > 0) ? 1 : -1;
			item.Pose.Orientation.x -= ANGLE(15.0f) * direction;

			if (IsPuzzleBallBlocked(item, PUZZLE_BALL_RADIUS * direction))
				rollVel = 0;
		}
		else if (abs(slope) > EPSILON || rollDirection != 0)
		{
			if ((slope < -EPSILON || rollDirection == -1) && !IsPuzzleBallBlocked(item, -PUZZLE_BALL_RADIUS))
			{
				rollVel = -PUZZLE_BALL_ACCEL;
				rollDirection = -1;
			}
			else if ((slope > EPSILON || rollDirection == 1) && !IsPuzzleBallBlocked(item, PUZZLE_BALL_RADIUS))
			{
				rollVel = PUZZLE_BALL_ACCEL;
				rollDirection = 1;
			}
		}

		if (rollVel < 0 && rollVel > -PUZZLE_BALL_VELOCITY_MAX)
			rollVel -= PUZZLE_BALL_ACCEL;
		else if (rollVel > 0 && rollVel < PUZZLE_BALL_VELOCITY_MAX)
			rollVel += PUZZLE_BALL_ACCEL;

		// Back to the start.
		if (rollVel == 0 && fallVel == 0.0f)
			restFrameCount++;
		else
			restFrameCount = 0;

		if (restFrameCount > PUZZLE_BALL_REST_FRAMES)
		{
			item.Pose.Orientation.x = 0;
			pos = item.StartPose.Position;
			item.ItemFlags[0] = 0;
			rollVel = 0;
			rollDirection = 0;
			restFrameCount = 0;
			item.DisableInterpolation = true;
			ItemNewRoom(itemNumber, item.ItemFlags[PUZZLE_BALL_START_ROOM]);
			RemoveActiveItem(itemNumber, false);

			Weather.Flash(255, 255, 255, FLASH_SPEED);
			SoundEffect(SFX_TR4_SAVE_CRYSTAL, &item.Pose);
		}
	}

	static void InitializeBall(ItemInfo& item)
	{
		if (item.TriggerFlags != PUZZLE_BALL)
			return;

		item.StartPose = item.Pose;
		item.ItemFlags[PUZZLE_BALL_START_ROOM] = item.RoomNumber;
	}

	static void ControlBall(short itemNumber, const std::function<void(short)>& control)
	{
		auto& item = g_Level.Items[itemNumber];

		if (item.TriggerFlags != PUZZLE_BALL)
			control(itemNumber);
		else if (TriggerActive(&item))
			ControlPuzzleBall(itemNumber);
	}

	// Wraps an object's control in one that decides when to run the original.
	static void WrapControl(GAME_OBJECT_ID objectID, void (*control)(short, const std::function<void(short)>&))
	{
		auto& object = Objects[objectID];
		if (!object.loaded || object.control == nullptr)
			return;

		object.control = [control, original = object.control](short itemNumber) { control(itemNumber, original); };
	}

	// Adds something to an object's initialization.
	static void WrapInitialize(GAME_OBJECT_ID objectID, void (*initialize)(ItemInfo&))
	{
		auto& object = Objects[objectID];
		if (!object.loaded)
			return;

		object.Initialize = [initialize, original = object.Initialize](short itemNumber)
		{
			if (original != nullptr)
				original(itemNumber);

			initialize(g_Level.Items[itemNumber]);
		};
	}

	void InitializeObjects()
	{
		if (!Enabled)
			return;

		InitializeEnemies();

		auto& node = Objects[ID_LARA_DOUBLE];
		if (node.loaded)
		{
			node.Initialize = InitializeNode;
			node.control = ControlNode;
			node.collision = CollideNode;
			node.HitRoutine = HitNode;
			node.HitPoints = NODE_HIT_POINTS;
			node.shadowType = ShadowMode::None;
		}

		WrapControl(ID_FLAME_EMITTER, ControlFlame);
		WrapControl(ID_FLAME_EMITTER2, ControlFlame);
		WrapControl(ID_FLAME_EMITTER3, ControlLaser);
		WrapControl(ID_TRAPDOOR2, ControlTrapdoor);

		if (Objects[ID_COG].loaded)
			Objects[ID_COG].collision = CollideCog;

		// Hangs there until a bolt lights it, see IgniteFires(), instead of burning down on its own.
		Objects[ID_FIREROPE].Initialize = nullptr;
		Objects[ID_FIREROPE].control = nullptr;
		Objects[ID_FIREROPE].collision = nullptr;

		WrapInitialize(ID_TWOBLOCK_PLATFORM, InitializePlatformSwitch);
		WrapControl(ID_TWOBLOCK_PLATFORM, ControlPlatformSwitch);

		// Always active, so that a platform is drawn as it was when a game is loaded.
		WrapInitialize(ID_EXPANDING_PLATFORM, [](ItemInfo& item)
		{
			item.AIBits |= ALL_AIOBJ;
			AddActiveItem(item.Index);
			item.Status = ITEM_ACTIVE;
		});

		WrapInitialize(ID_ROLLINGBALL, InitializeBall);
		WrapControl(ID_ROLLINGBALL, ControlBall);

		if (Objects[ID_ROLLINGBALL].loaded)
		{
			// A ball time is stopped for can be touched.
			Objects[ID_ROLLINGBALL].collision = [original = Objects[ID_ROLLINGBALL].collision](short itemNumber, ItemInfo* laraItem, CollisionInfo* coll)
			{
				if (g_Level.Items[itemNumber].AfterDeath < 0)
					ObjectCollision(itemNumber, laraItem, coll);
				else
					original(itemNumber, laraItem, coll);
			};
		}
	}
}
