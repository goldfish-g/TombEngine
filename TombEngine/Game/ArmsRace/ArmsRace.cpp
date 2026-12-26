#include "framework.h"
#include "Game/ArmsRace/ArmsRace.h"

// Arms Race (level 3457 on TRCustoms), by JesseG (wolfcheese): the switch, the timers and the weapons.
// Adapted from https://github.com/wolfcheese/ArmsRace, published there in 2022 without a licence file; used
// here with credit. Runs only for a game whose scripts turn it on (see ArmsRace.h).

#include "Game/camera.h"
#include "Game/control/los.h"
#include "Game/control/trigger.h"
#include "Game/effects/debris.h"
#include "Game/effects/tomb4fx.h"
#include "Game/effects/weather.h"
#include "Game/items.h"
#include "Game/Lara/lara.h"
#include "Game/Lara/lara_fire.h"
#include "Game/Lara/lara_helpers.h"
#include "Game/Lara/lara_one_gun.h"
#include "Game/room.h"
#include "Game/Setup.h"
#include "Specific/level.h"

using namespace TEN::Effects::Environment;

namespace TEN::ArmsRace
{
	constexpr auto TARGET_HEADING_LEEWAY = ANGLE(15.0f);

	constexpr auto BOLT_HIT_RADIUS		 = CLICK(0.5f);
	constexpr auto BOLT_EXPLODE_RADIUS	 = BLOCK(2);
	constexpr auto BOLT_RADIUS_TOLERANCE = CLICK(0.5f);
	constexpr auto BOLT_CHECK_DISTANCE	 = BLOCK(2);

	constexpr auto FIRE_ROPE_MESH_COUNT = 14;

	bool Enabled		= false;
	int	 FreezeTimer	= 0;
	int	 AntiGravTimer	= 0;
	int	 BossItemNumber = NO_VALUE;

	void Reset()
	{
		FreezeTimer	   = 0;
		AntiGravTimer  = 0;
		BossItemNumber = NO_VALUE;
	}

	// Once per game frame.
	void Update()
	{
		if (!Enabled)
			return;

		if (FreezeTimer > 0)
			FreezeTimer--;

		if (AntiGravTimer > 0)
			AntiGravTimer--;

		if (BossItemNumber != NO_VALUE && g_Level.Items[BossItemNumber].HitPoints <= 0)
			BossItemNumber = NO_VALUE;

		UpdateSecondsLeft();
	}

	// The level's rooms without a second state belonged to group 0 in the author's engine: a node in such a
	// room flips that group, and where it is flipped, their walls count as iced too.
	int GetFlipNumber(int roomNumber)
	{
		return std::clamp(g_Level.Rooms[roomNumber].flipNumber, 0, MAX_FLIPMAP - 1);
	}

	bool IsRoomFlipped(int roomNumber)
	{
		return FlipStats[GetFlipNumber(roomNumber)];
	}

	// The antigravity node halves the pull on the player.
	float GetGravityMultiplier(float verticalVel)
	{
		return ((AntiGravTimer > 0 && verticalVel < VERTICAL_VELOCITY_GRAVITY_THRESHOLD) ? 0.5f : 1.0f);
	}

	// Scenes put a weapon in the player's hand, which goes when the animation frees the hands.
	void EmptyHands(ItemInfo& laraItem)
	{
		if (!Enabled)
			return;

		laraItem.Model.MeshIndex[LM_LHAND] = Objects[ID_LARA_SKIN].meshIndex + LM_LHAND;
		laraItem.Model.MeshIndex[LM_RHAND] = Objects[ID_LARA_SKIN].meshIndex + LM_RHAND;
	}

	// A frozen item has a negative AfterDeath that counts back up to 0; until then it doesn't move or act.
	bool SkipFrozenItem(ItemInfo& item)
	{
		if (!Enabled || item.AfterDeath >= 0)
			return false;

		item.AfterDeath++;
		return true;
	}

	static bool IsFlameEmitter(const ItemInfo& item)
	{
		return (item.ObjectNumber == ID_FLAME_EMITTER || item.ObjectNumber == ID_FLAME_EMITTER2);
	}

	// A shot which uses a weapon's power instead of hurting an enemy costs no ammo, and can be fired without any.
	static bool IsFreeShotTarget(const ItemInfo& item)
	{
		return (Objects[item.ObjectNumber].damageType != DamageMode::Any || item.ObjectNumber == ID_LARA_DOUBLE);
	}

	bool IsFreeShot(const ItemInfo& laraItem)
	{
		if (!Enabled)
			return false;

		const auto& player = GetLaraInfo(laraItem);

		if (player.TargetEntity != nullptr)
			return (!player.TargetEntity->IsCreature() || IsFreeShotTarget(*player.TargetEntity));

		if (player.Control.Look.IsUsingLasersight)
		{
			// LOS() collects the rooms ObjectOnLOS2() looks for items in.
			auto origin = Camera.pos;
			auto target = Camera.target;
			LOS(&origin, &target);

			auto pos = Vector3i::Zero;
			StaticMesh* staticObj = nullptr;
			int itemNumber = ObjectOnLOS2(&Camera.pos, &target, &pos, &staticObj);
			if (itemNumber == NO_LOS_ITEM || itemNumber <= 0)
				return false;

			const auto& item = g_Level.Items[itemNumber];
			return (item.IsCreature() && IsFreeShotTarget(item));
		}

		return false;
	}

	// Nodes can only be aimed at with the weapon that works on them.
	bool CanTargetCreature(const ItemInfo& item, LaraWeaponType weaponType)
	{
		if (!Enabled || item.ObjectNumber != ID_LARA_DOUBLE)
			return true;

		switch (item.TriggerFlags)
		{
		case NODE_TELEPORT:
			return (weaponType == LaraWeaponType::Revolver);

		case NODE_ICE:
			return (weaponType == LaraWeaponType::Uzi || weaponType == LaraWeaponType::Crossbow);

		case NODE_ANTIGRAV:
			return (weaponType == LaraWeaponType::RocketLauncher);

		default:
			return false;
		}
	}

	// The shotgun stops traps, the uzis put fires out and the crossbow lights them again.
	static bool CanTargetObject(const ItemInfo& item, LaraWeaponType weaponType)
	{
		switch (weaponType)
		{
		case LaraWeaponType::Shotgun:
			switch (item.ObjectNumber)
			{
			case ID_EXPANDING_PLATFORM:
			case ID_COG:
			case ID_PLINTH_BLADE:
				return true;

			case ID_TRAPDOOR2:
				return (item.ItemFlags[2] != 0);

			case ID_ROLLINGBALL:
				return (item.ItemFlags[0] != 0 || item.Animation.Velocity.y != 0.0f);

			default:
				return false;
			}

		case LaraWeaponType::Uzi:
			return (IsFlameEmitter(item) && item.ItemFlags[STATE_FLAG] >= 0);

		case LaraWeaponType::Crossbow:
			return ((IsFlameEmitter(item) || item.ObjectNumber == ID_FIREROPE) && item.ItemFlags[STATE_FLAG] < 0);

		default:
			return false;
		}
	}

	// Adds the traps and fires the drawn weapon works on to the enemies FindNewTarget() has already found.
	void FindObjectTargets(const ItemInfo& laraItem, const WeaponInfo& weapon, const GameVector& origin, unsigned int& targetCount,
						   ItemInfo*& closestItem, float& closestDistance, short& closestHeadingAngle)
	{
		if (!Enabled)
			return;

		auto& player = GetLaraInfo(const_cast<ItemInfo&>(laraItem));
		auto weaponType = player.Control.Weapon.GunType;

		if (weaponType != LaraWeaponType::Shotgun && weaponType != LaraWeaponType::Uzi && weaponType != LaraWeaponType::Crossbow)
			return;

		for (auto& item : g_Level.Items)
		{
			if (!item.Active || !CanTargetObject(item, weaponType))
				continue;

			float distance = Vector3::Distance(origin.ToVector3(), item.Pose.Position.ToVector3());
			if (distance >= weapon.TargetDist)
				continue;

			auto losOrigin = origin;
			auto target = GetTargetPoint(item);
			if (!LOS(&losOrigin, &target))
				continue;

			auto orient = Geometry::GetOrientToPoint(origin.ToVector3(), target.ToVector3()) - (laraItem.Pose.Orientation + player.ExtraTorsoRot);
			if (orient.x < weapon.LockOrientConstraint.first.x || orient.y < weapon.LockOrientConstraint.first.y ||
				orient.x > weapon.LockOrientConstraint.second.x || orient.y > weapon.LockOrientConstraint.second.y)
			{
				continue;
			}

			if (targetCount >= player.TARGET_COUNT_MAX - 1)
				return;

			player.TargetList[targetCount] = &item;
			targetCount++;

			if (abs(orient.y) < (closestHeadingAngle + TARGET_HEADING_LEEWAY) && distance < closestDistance)
			{
				closestItem = &item;
				closestDistance = distance;
				closestHeadingAngle = abs(orient.y);
			}
		}
	}

	// Trapdoors and platforms are floor, which hides their own middle: aim above them.
	int GetTargetHeightOffset(const ItemInfo& item)
	{
		if (!Enabled || (item.ObjectNumber != ID_TRAPDOOR2 && item.ObjectNumber != ID_EXPANDING_PLATFORM))
			return 0;

		return -CLICK(1);
	}

	void HandleWeaponHit(LaraWeaponType weaponType, ItemInfo& target)
	{
		if (!Enabled)
			return;

		if (weaponType == LaraWeaponType::Shotgun)
		{
			// Time stop.
			if (FreezeTimer <= 0 && target.ObjectNumber != ID_HORSEMAN)
			{
				Weather.Flash(2, 37, 179, FLASH_SPEED);
				target.AfterDeath = -(FREEZE_FRAME_COUNT + 1);
				FreezeTimer = FREEZE_FRAME_COUNT;
			}
		}
		else if (weaponType == LaraWeaponType::Uzi && IsFlameEmitter(target) && target.ItemFlags[STATE_FLAG] >= 0)
		{
			// Ice.
			Weather.Flash(7, 215, 247, FLASH_SPEED);
			target.ItemFlags[STATE_FLAG] = -1;
		}
	}

	static bool IsNearBolt(const ItemInfo& bolt, const ItemInfo& item, int radius)
	{
		radius += BOLT_RADIUS_TOLERANCE;

		auto offset = bolt.Pose.Position - item.Pose.Position;
		if (abs(offset.x) > BOLT_CHECK_DISTANCE || abs(offset.y) > BOLT_CHECK_DISTANCE || abs(offset.z) > BOLT_CHECK_DISTANCE)
			return false;

		auto bounds = GameBoundingBox(&item);
		if ((offset.y + radius) < bounds.Y1 || (offset.y - radius) > bounds.Y2)
			return false;

		float sinY = phd_sin(item.Pose.Orientation.y);
		float cosY = phd_cos(item.Pose.Orientation.y);
		int relX = (offset.x * cosY) - (offset.z * sinY);
		int relZ = (offset.z * cosY) + (offset.x * sinY);

		return ((relX + radius) >= bounds.X1 && (relX - radius) <= bounds.X2 &&
				(relZ + radius) >= bounds.Z1 && (relZ - radius) <= bounds.Z2);
	}

	// Explosive bolts light what they reach. Returns true if there was anything to light, on which the bolt goes off.
	bool IgniteFires(ItemInfo& projectile, const Vector3i& prevPos, bool hasHit)
	{
		if (!Enabled || projectile.ObjectNumber != ID_CROSSBOW_BOLT || projectile.ItemFlags[0] != (int)ProjectileType::Explosive)
			return false;

		// The bolt has gone into the wall by now if that is what it hit.
		auto bolt = Pose(hasHit ? prevPos : projectile.Pose.Position, projectile.Pose.Orientation);
		std::swap(projectile.Pose, bolt);

		bool isFound = false;
		for (int roomNumber : g_Level.Rooms[projectile.RoomNumber].NeighborRoomNumbers)
		{
			for (int itemNumber : g_Level.Rooms[roomNumber].itemNumbers)
			{
				auto& item = g_Level.Items[itemNumber];
				if (!IsFlameEmitter(item) && item.ObjectNumber != ID_FIREROPE)
					continue;

				if (!IsNearBolt(projectile, item, hasHit ? BOLT_EXPLODE_RADIUS : BOLT_HIT_RADIUS))
					continue;

				isFound = true;

				if (item.ObjectNumber == ID_FIREROPE)
				{
					if (item.ItemFlags[STATE_FLAG] > 0)
						continue;

					item.ItemFlags[STATE_FLAG] = 1;
					TestTriggers(&item, true);

					for (int i = 0; i < FIRE_ROPE_MESH_COUNT; i++)
						ExplodeItemNode(&item, i, 0, BODY_DO_EXPLOSION);
				}
				else if (item.ItemFlags[STATE_FLAG] < 0)
				{
					Weather.Flash(242, 161, 22, FLASH_SPEED);
					item.ItemFlags[STATE_FLAG] = 0;
				}
			}
		}

		std::swap(projectile.Pose, bolt);
		return isFound;
	}

	bool IsNode(const ItemInfo& item)
	{
		return (Enabled && item.ObjectNumber == ID_LARA_DOUBLE);
	}

	// Nodes are invisible, so they must not stop a shot meant for something else.
	bool IsNodeInTheWay(const ItemInfo& item)
	{
		if (!IsNode(item))
			return false;

		const auto& player = GetLaraInfo(*LaraItem);
		return (player.TargetEntity != nullptr && !player.Control.Look.IsUsingLasersight && player.TargetEntity->Index != item.Index);
	}

	// Bolts fly through what they light, see IgniteFires().
	bool IsIgnoredByProjectile(const ItemInfo& projectile, const ItemInfo& item)
	{
		if (!Enabled)
			return false;

		if (projectile.ObjectNumber == ID_CROSSBOW_BOLT && (IsFlameEmitter(item) || item.ObjectNumber == ID_FIREROPE))
			return true;

		return ((projectile.ObjectNumber == ID_ROCKET || projectile.ObjectNumber == ID_CROSSBOW_BOLT) && IsNodeInTheWay(item));
	}
}
