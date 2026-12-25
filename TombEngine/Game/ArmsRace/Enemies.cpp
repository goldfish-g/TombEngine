#include "framework.h"
#include "Game/ArmsRace/ArmsRace.h"

// Arms Race (level 3457 on TRCustoms), by JesseG (wolfcheese): the enemies, each of which has one of the powers.
// Adapted from https://github.com/wolfcheese/ArmsRace, published there in 2022 without a licence file; used
// here with credit. Runs only for a game whose scripts turn it on (see ArmsRace.h).

#include "Game/Animation/Animation.h"
#include "Game/collision/collide_item.h"
#include "Game/collision/collide_room.h"
#include "Game/collision/floordata.h"
#include "Game/control/box.h"
#include "Game/control/lot.h"
#include "Game/effects/debris.h"
#include "Game/effects/effects.h"
#include "Game/effects/tomb4fx.h"
#include "Game/effects/weather.h"
#include "Game/itemdata/creature_info.h"
#include "Game/items.h"
#include "Game/Lara/lara.h"
#include "Game/Lara/lara_helpers.h"
#include "Game/misc.h"
#include "Game/room.h"
#include "Game/Setup.h"
#include "Objects/Effects/enemy_missile.h"
#include "Specific/level.h"

using namespace TEN::Animation;
using namespace TEN::Effects::Environment;
using namespace TEN::Entities::Effects;

namespace TEN::ArmsRace
{
	static CreatureInfo& GetCreature(const ItemInfo& item)
	{
		return *GetCreatureInfo(const_cast<ItemInfo*>(&item));
	}

	// Hit points

	void InitializeEnemies()
	{
		Objects[ID_BADDY1].HitPoints			 = 190;
		Objects[ID_BADDY2].HitPoints			 = 190;
		Objects[ID_SAS_CAIRO].HitPoints			 = 150;
		Objects[ID_DEMIGOD3].HitPoints			 = 100;
		Objects[ID_HORSEMAN].HitPoints			 = 100;
		Objects[ID_WORKER_FLAMETHROWER].HitPoints = 100;
		Objects[ID_ROMAN_GOD1].HitPoints		 = 600;
	}

	void SetBoss(const ItemInfo& item, bool isReplacing)
	{
		if (Enabled && (isReplacing || BossItemNumber == NO_VALUE))
			BossItemNumber = item.Index;
	}

	// How far enemies see, as a multiple of the usual distance.
	int GetVisibilityMultiplier()
	{
		return (Enabled ? 2 : 1);
	}

	// Stops time for the player.
	static void FreezePlayer(int frameCount)
	{
		LaraItem->AfterDeath = -frameCount;
		FreezeTimer = FREEZE_FRAME_COUNT;
		Weather.Flash(2, 37, 179, FLASH_SPEED);
	}

	// From a joint towards the enemy's enemy.
	static Pose GetMissilePose(const ItemInfo& item, int jointIndex)
	{
		constexpr auto OFFSET = Vector3i(0, -96, 144);

		const auto& creature = GetCreature(item);
		auto origin = GetJointPosition(item, jointIndex, OFFSET);

		auto orient = item.Pose.Orientation;
		if (creature.Enemy != nullptr)
			orient = Geometry::GetOrientToPoint(origin.ToVector3(), creature.Enemy->Pose.Position.ToVector3());

		return Pose(origin, orient);
	}

	// Baddies. ItemFlags[STATE_FLAG] counts down until the first one can stop time again.

	constexpr auto BADDY_OCB_DROP  = 997;
	constexpr auto BADDY_OCB_VAULT = 998;
	constexpr auto BADDY_OCB_JUMP  = 999;
	constexpr auto BADDY_OCB_BOSS  = 999; // ID_BADDY1.

	constexpr auto BADDY_FREEZE_DELAY			= FREEZE_FRAME_COUNT * 2;
	constexpr auto BADDY_FIRE_CHECK_RADIUS		= CLICK(2);
	constexpr auto BADDY_FIRE_OUT_FRAME			= 47;

	constexpr auto BADDY_STATE_JUMP_FORWARD		= 33;
	constexpr auto BADDY_STATE_JUMP_OFF_4_STEPS = 42;
	constexpr auto BADDY_STATE_PUT_FIRE_OUT		= 45;
	constexpr auto BADDY_STATE_ANTIGRAV_JUMP	= 45; // ID_BADDY2.
	constexpr auto BADDY_STATE_ANTIGRAV_VAULT	= 46; // ID_BADDY2.

	constexpr auto BADDY_ANIM_STAND_TO_JUMP_FORWARD = 55;
	constexpr auto BADDY_ANIM_JUMP_OFF_4_STEPS		= 65;
	constexpr auto BADDY_ANIM_PUT_FIRE_OUT			= 72;
	constexpr auto BADDY_ANIM_ANTIGRAV_VAULT		= 72; // ID_BADDY2.

	// These OCBs mean something else here than they do for other baddies.
	bool IsSpecialBaddy(const ItemInfo& item)
	{
		return (Enabled && item.TriggerFlags >= BADDY_OCB_DROP && item.TriggerFlags <= BADDY_OCB_JUMP);
	}

	bool IsCrouchingBaddy(const ItemInfo& item)
	{
		return (!IsSpecialBaddy(item) || (item.ObjectNumber == ID_BADDY1 && item.TriggerFlags == BADDY_OCB_BOSS));
	}

	static void StartBaddyLeap(ItemInfo& item, int animNumber, int state)
	{
		item.TriggerFlags = 10;
		item.Animation.AnimNumber = animNumber;
		item.Animation.FrameNumber = 0;
		item.Animation.ActiveState = state;

		GetCreature(item).MaxTurn = 0;
		Weather.Flash(28, 242, 24, FLASH_SPEED);
	}

	// Returns true if there is nothing more for the baddy to do in this frame.
	bool UpdateBaddy(ItemInfo& item)
	{
		if (!Enabled)
			return false;

		if (item.ItemFlags[STATE_FLAG] > 0)
			item.ItemFlags[STATE_FLAG]--;

		if (Lara.TargetEntity == &item)
			SetBoss(item, false);

		if (item.ObjectNumber == ID_BADDY2)
		{
			// Low gravity takes them down, up or over a gap.
			switch (item.TriggerFlags)
			{
			case BADDY_OCB_DROP:
				StartBaddyLeap(item, BADDY_ANIM_JUMP_OFF_4_STEPS, BADDY_STATE_JUMP_OFF_4_STEPS);
				return true;

			case BADDY_OCB_VAULT:
				StartBaddyLeap(item, BADDY_ANIM_ANTIGRAV_VAULT, BADDY_STATE_ANTIGRAV_VAULT);
				return true;

			case BADDY_OCB_JUMP:
				StartBaddyLeap(item, BADDY_ANIM_STAND_TO_JUMP_FORWARD, BADDY_STATE_JUMP_FORWARD);
				item.Animation.TargetState = BADDY_STATE_ANTIGRAV_JUMP;
				GetCreature(item).LOT.IsJumping = true;
				return true;
			}

			return false;
		}

		// The first one puts out a fire they come near, which burns them.
		for (auto& flame : g_Level.Items)
		{
			if (flame.ObjectNumber != ID_FLAME_EMITTER || flame.ItemFlags[STATE_FLAG] < 0 || flame.RoomNumber != item.RoomNumber)
				continue;

			if (!ItemNearTarget(flame.Pose.Position, &item, BADDY_FIRE_CHECK_RADIUS))
				continue;

			item.HitPoints--;
			if (item.Animation.ActiveState != BADDY_STATE_PUT_FIRE_OUT)
			{
				SetAnimation(item, BADDY_ANIM_PUT_FIRE_OUT);
			}
			else if (item.Animation.FrameNumber >= BADDY_FIRE_OUT_FRAME)
			{
				flame.ItemFlags[STATE_FLAG] = -1;
			}

			break;
		}

		return false;
	}

	bool IsBaddyResting(const ItemInfo& item)
	{
		return (Enabled && item.ObjectNumber == ID_BADDY1 && item.ItemFlags[STATE_FLAG] != 0);
	}

	// Moves on for a while after stopping time.
	bool IsBaddyMovingOn(const ItemInfo& item)
	{
		return (Enabled && item.ItemFlags[STATE_FLAG] > FREEZE_FRAME_COUNT);
	}

	// Stays in the room until the player comes in.
	bool IsBaddyWaiting(const ItemInfo& item)
	{
		return (Enabled && item.ObjectNumber == ID_BADDY1 && item.RoomNumber != LaraItem->RoomNumber);
	}

	void HandlePlayerShot(ItemInfo& item)
	{
		if (!Enabled || item.ObjectNumber != ID_BADDY1 || item.TriggerFlags != BADDY_OCB_BOSS)
			return;

		if (FreezeTimer > 0 || item.ItemFlags[STATE_FLAG] > 0)
			return;

		FreezePlayer(FREEZE_FRAME_COUNT);
		item.ItemFlags[STATE_FLAG] = BADDY_FREEZE_DELAY;
	}

	// SAS. ItemFlags[STATE_FLAG] counts the frames since the last teleport, ItemFlags[6] has the node it went to.

	constexpr auto SAS_OCB_BOSS				 = 999;
	constexpr auto SAS_LAST_NODE_FLAG		 = 6;
	constexpr auto SAS_NODE_COUNT			 = 4;
	constexpr auto SAS_TELEPORT_DELAY		 = 60;
	constexpr auto SAS_TELEPORT_INTERVAL	 = 30;
	constexpr auto SAS_SURE_TELEPORT_DELAY	 = 480;

	static bool IsTeleportingSas(const ItemInfo& item)
	{
		return (Enabled && item.ObjectNumber == ID_SAS_CAIRO && item.TriggerFlags == SAS_OCB_BOSS);
	}

	bool HasSasTarget(const ItemInfo& item)
	{
		return (IsTeleportingSas(item) && GetCreature(item).Enemy != nullptr);
	}

	// Aiming at a node, which the shot takes them to.
	bool IsSasTeleporting(const ItemInfo& item)
	{
		return (IsTeleportingSas(item) && !GetCreature(item).Enemy.IsLara());
	}

	void UpdateSas(ItemInfo& item)
	{
		if (!IsTeleportingSas(item))
			return;

		if (Lara.TargetEntity == &item)
			SetBoss(item, false);

		short& timer = item.ItemFlags[STATE_FLAG];
		if (++timer < SAS_TELEPORT_DELAY || (timer % SAS_TELEPORT_INTERVAL) != 0)
			return;

		auto nodes = std::vector<int>{};
		for (int itemNumber : g_Level.Rooms[item.RoomNumber].itemNumbers)
		{
			const auto& node = g_Level.Items[itemNumber];
			if (node.ObjectNumber == ID_LARA_DOUBLE && node.TriggerFlags == NODE_TELEPORT && node.RoomNumber == item.RoomNumber)
				nodes.push_back(itemNumber);

			if (nodes.size() >= SAS_NODE_COUNT)
				break;
		}

		if (nodes.size() < SAS_NODE_COUNT)
			return;

		// Every other time at first, always after a while.
		int index = GetRandomControl() & ((timer >= SAS_SURE_TELEPORT_DELAY) ? 3 : 7);
		if (index >= SAS_NODE_COUNT || nodes[index] == item.ItemFlags[SAS_LAST_NODE_FLAG])
			return;

		GetCreature(item).Enemy = &g_Level.Items[nodes[index]];
		item.ItemFlags[SAS_LAST_NODE_FLAG] = nodes[index];
		timer = 0;
	}

	bool TeleportToNode(ItemInfo& item, const ItemInfo& enemy)
	{
		if (!Enabled || enemy.ObjectNumber != ID_LARA_DOUBLE || enemy.TriggerFlags != NODE_TELEPORT)
			return false;

		item.Pose.Position =
		item.StartPose.Position = enemy.Pose.Position;
		item.Location = RoomVector(enemy.RoomNumber, enemy.Pose.Position.y);
		item.ItemFlags[STATE_FLAG] = 0;

		Weather.Flash(153, 7, 186, FLASH_SPEED);
		GetCreature(item).Enemy = LaraItem;
		return true;
	}

	// Demigods

	constexpr auto DEMIGOD_MISSILE_JOINT = 14;
	constexpr auto DEMIGOD_SHOT_COUNT	 = 4;

	Pose GetDemigodMissilePose(const ItemInfo& item, const Pose& pose)
	{
		return (Enabled ? GetMissilePose(item, DEMIGOD_MISSILE_JOINT) : pose);
	}

	int GetDemigodMissileSpeedMultiplier()
	{
		return (Enabled ? 3 : 1);
	}

	// Four shots one after the other instead of one.
	bool IsDemigodShotFrame(const ItemInfo& item)
	{
		return (item.Animation.FrameNumber < (Enabled ? DEMIGOD_SHOT_COUNT : 1));
	}

	// Last boss, ID_ROMAN_GOD1. ItemFlags[4] has the arena's room, whose flipped side is iced over, and
	// ItemFlags[5] the attack: ice while that is the way to the player, and fire once up on the ledge.

	constexpr auto STATUE_ROOM_FLAG	  = 4;
	constexpr auto STATUE_ATTACK_FLAG = 5;
	constexpr auto STATUE_PARTS_FLAG  = 6;
	constexpr auto STATUE_ATTACK_FIRE = 0;
	constexpr auto STATUE_ATTACK_ICE  = 1;

	constexpr auto STATUE_LEDGE_OCB	   = 999; // ID_CAMERA_TARGET the boss leaps from.
	constexpr auto STATUE_LANDING_OCB  = 998; // ID_CAMERA_TARGET the boss leaps to.
	constexpr auto STATUE_FLAME_COUNT  = 8;
	constexpr auto STATUE_MISSILE_JOINT = 14;
	constexpr auto STATUE_ATTACK_FRAME_MIN = 105;
	constexpr auto STATUE_ATTACK_FRAME_MAX = 110;
	constexpr auto STATUE_FREEZE_RANGE	   = BLOCK(2);
	constexpr auto STATUE_FREEZE_HIT	   = 60;

	constexpr auto STATUE_STATE_IDLE	 = 1;
	constexpr auto STATUE_STATE_SCREAM	 = 2;
	constexpr auto STATUE_STATE_ATTACK_1 = 3;
	constexpr auto STATUE_STATE_ATTACK_2 = 4;
	constexpr auto STATUE_STATE_ATTACK_3 = 5;
	constexpr auto STATUE_STATE_WALK	 = 7;
	constexpr auto STATUE_STATE_ATTACK_4 = 9;
	constexpr auto STATUE_STATE_TURN_180 = 10;

	constexpr auto STATUE_ANIM_LEAP_START = 17;
	constexpr auto STATUE_ANIM_LEAP_END	  = 18;

	static int	 StatuePrevTargetState = 0;
	static short StatuePrevFlags	   = 0;

	static ItemInfo* FindCameraTarget(int ocb)
	{
		for (auto& item : g_Level.Items)
		{
			if (item.ObjectNumber == ID_CAMERA_TARGET && item.TriggerFlags == ocb)
				return &item;
		}

		return nullptr;
	}

	static bool IsArenaIced(const ItemInfo& item)
	{
		return IsRoomFlipped(item.ItemFlags[STATUE_ROOM_FLAG]);
	}

	static void AttackWithFire(ItemInfo& item)
	{
		auto pose = GetMissilePose(item, STATUE_MISSILE_JOINT);
		pose.Position.y -= (GetRandomControl() & 0x3F) + 32;
		pose.Orientation.z = 0;

		int fxNumber = CreateNewEffect(item.RoomNumber, ID_ENERGY_BUBBLES, pose);
		if (fxNumber != NO_VALUE)
		{
			auto& fx = g_Level.Items[fxNumber];
			auto& fxInfo = GetFXInfo(fx);

			fx.Pose = pose;
			fx.RoomNumber = item.RoomNumber;
			fx.Animation.Velocity.z = (GetRandomControl() & 0x1F) + 300;
			fx.Model.MeshIndex = { (int)Objects[ID_ENERGY_BUBBLES].meshIndex + 5 };
			fxInfo.Counter = 31;
			fxInfo.Flag1 = (int)MissileType::CrocgodMutant;
		}

		// Light the arena's fires.
		int flameCount = 0;
		for (auto& flame : g_Level.Items)
		{
			if (flame.ObjectNumber != ID_FLAME_EMITTER || flame.RoomNumber != item.ItemFlags[STATUE_ROOM_FLAG])
				continue;

			if (flame.Status != ITEM_ACTIVE)
			{
				flame.Status = ITEM_ACTIVE;
				flame.Flags |= IFLAG_ACTIVATION_MASK;
				AddActiveItem(flame.Index);
			}

			flame.ItemFlags[STATE_FLAG] = 1;

			flameCount++;
			if (flameCount >= STATUE_FLAME_COUNT)
				break;
		}

		if (IsArenaIced(item))
		{
			Weather.Flash(242, 161, 22, FLASH_SPEED);
			DoFlipMap(GetFlipNumber(item.ItemFlags[STATUE_ROOM_FLAG]));
		}
	}

	static void AttackWithIce(ItemInfo& item)
	{
		if (IsArenaIced(item))
			return;

		Weather.Flash(7, 215, 247, FLASH_SPEED);
		DoFlipMap(GetFlipNumber(item.ItemFlags[STATUE_ROOM_FLAG]));
	}

	bool IsStatueBurning(const ItemInfo& item)
	{
		return (Enabled && item.ItemFlags[STATUE_ATTACK_FLAG] == STATUE_ATTACK_FIRE);
	}

	void InitializeStatue(ItemInfo& item)
	{
		if (!Enabled)
			return;

		item.ItemFlags[STATUE_ROOM_FLAG] = item.RoomNumber;
		item.ItemFlags[STATUE_ATTACK_FLAG] = STATUE_ATTACK_ICE;
	}

	// The parts it has lost. The item's own flags for that need an object with broken parts, which the level lacks.
	static short GetStatuePartFlag(int meshIndex)
	{
		return (1 << (meshIndex % 16));
	}

	static bool HasLostStatuePart(const ItemInfo& item, int meshIndex)
	{
		return (item.ItemFlags[STATUE_PARTS_FLAG] & GetStatuePartFlag(meshIndex));
	}

	static void ShedStatueMesh(ItemInfo& item, int meshIndex, int bits)
	{
		ExplodeItemNode(&item, meshIndex, 0, bits);
		item.MeshBits |= 1 << meshIndex;
		item.ItemFlags[STATUE_PARTS_FLAG] |= GetStatuePartFlag(meshIndex);
	}

	bool IsStatuePartBroken(ItemInfo& item, int meshIndex)
	{
		return (Enabled ? HasLostStatuePart(item, meshIndex) : item.TestMeshSwapFlags(1 << meshIndex));
	}

	// Before the boss's own update. It loses its parts at other hit points, without flinching. Returns true if so.
	bool BeginStatueUpdate(ItemInfo& item)
	{
		if (!Enabled)
			return false;

		if (item.HitPoints < 1)
		{
			if (!HasLostStatuePart(item, 16))
				ShedStatueMesh(item, 16, 8);
		}
		else
		{
			if (item.HitPoints < 125 && !HasLostStatuePart(item, 8))
			{
				ShedStatueMesh(item, 8, 8);
			}
			else if (item.HitPoints < 300 && !HasLostStatuePart(item, 10))
			{
				ShedStatueMesh(item, 10, 32);
				ExplodeItemNode(&item, 11, 0, 32);

				// Leaps up to the ledge.
				const auto* ledge = FindCameraTarget(STATUE_LEDGE_OCB);
				if (ledge != nullptr)
					item.Pose.Position = ledge->Pose.Position;

				item.Pose.Orientation.y = ANGLE(180.0f);
				item.Animation.AnimNumber = STATUE_ANIM_LEAP_START;
				item.Animation.FrameNumber = 0;
				item.ItemFlags[STATUE_ATTACK_FLAG] = STATUE_ATTACK_FIRE;
				Weather.Flash(28, 242, 24, FLASH_SPEED);
			}
			else if (item.HitPoints < 450 && !HasLostStatuePart(item, 4))
			{
				ShedStatueMesh(item, 4, 8);
			}

			SetBoss(item, true);
		}

		StatuePrevTargetState = item.Animation.TargetState;
		StatuePrevFlags = GetCreature(item).Flags;
		return true;
	}

	// After the boss's own decisions and before it is animated: what it does instead.
	void EndStatueUpdate(ItemInfo& item, const AI_INFO& ai)
	{
		if (!Enabled)
			return;

		auto& creature = GetCreature(item);

		// Lava hurts it.
		short roomNumber = item.RoomNumber;
		const auto* sector = GetFloor(item.Pose.Position.x, item.Pose.Position.y, item.Pose.Position.z, &roomNumber);
		bool isInLava = (sector != nullptr && sector->Flags.Death);
		if (isInLava)
		{
			item.HitPoints--;
			item.ItemFlags[STATUE_ATTACK_FLAG] = STATUE_ATTACK_ICE;
		}

		// Can only walk to the player over ice.
		bool canWalk = (IsArenaIced(item) && item.ItemFlags[STATUE_ATTACK_FLAG] == STATUE_ATTACK_ICE);
		int approachState = canWalk ? STATUE_STATE_WALK : STATUE_STATE_SCREAM;

		switch (item.Animation.ActiveState)
		{
		case STATUE_STATE_IDLE:
			if (item.AIBits || creature.Mood != MoodType::Attack)
			{
				if (creature.Mood != MoodType::Attack)
					item.Animation.TargetState = approachState;
				else
					item.Animation.TargetState = isInLava ? STATUE_STATE_SCREAM : StatuePrevTargetState;
			}
			else if (ai.angle > ANGLE(112.5f) || ai.angle < ANGLE(-112.5f))
			{
				item.Animation.TargetState = STATUE_STATE_TURN_180;
			}
			else if (ai.ahead && ai.distance < SQUARE(BLOCK(1)))
			{
				item.Animation.TargetState = STATUE_STATE_ATTACK_1;
			}
			else
			{
				item.Animation.TargetState = approachState;
			}

			break;

		case STATUE_STATE_WALK:
			if (IsArenaIced(item) && ai.distance >= SQUARE(BLOCK(1)) && !(ai.bite && ai.distance < SQUARE(BLOCK(1.75f))))
				item.Animation.TargetState = isInLava ? STATUE_STATE_SCREAM : StatuePrevTargetState;

			break;

		case STATUE_STATE_SCREAM:
			if (TestAnimFrameRange(item, STATUE_ATTACK_FRAME_MIN, STATUE_ATTACK_FRAME_MAX))
			{
				if (item.ItemFlags[STATUE_ATTACK_FLAG] == STATUE_ATTACK_FIRE)
					AttackWithFire(item);
				else
					AttackWithIce(item);
			}

			if (isInLava)
				item.Animation.TargetState = STATUE_STATE_SCREAM;

			break;

		case STATUE_STATE_ATTACK_1:
		case STATUE_STATE_ATTACK_2:
		case STATUE_STATE_ATTACK_3:
		case STATUE_STATE_ATTACK_4:
			// Stops time for the player: a while if hit, longer if near where the hammer lands.
			if (ai.distance < SQUARE(STATUE_FREEZE_RANGE) && FreezeTimer <= 0)
			{
				if (!StatuePrevFlags && creature.Flags)
				{
					FreezePlayer(STATUE_FREEZE_HIT);
				}
				else if (item.Animation.ActiveState == STATUE_STATE_ATTACK_1 && item.Animation.FrameNumber == 34 && !item.TriggerFlags)
				{
					FreezePlayer(FREEZE_FRAME_COUNT);
				}
			}

			if (isInLava)
				item.Animation.TargetState = STATUE_STATE_SCREAM;

			break;

		default:
			if (isInLava)
				item.Animation.TargetState = STATUE_STATE_SCREAM;

			break;
		}

		if (item.Animation.AnimNumber == STATUE_ANIM_LEAP_START || item.Animation.AnimNumber == STATUE_ANIM_LEAP_END)
		{
			item.Pose.Orientation.y = ANGLE(180.0f);

			const auto* landing = FindCameraTarget(STATUE_LANDING_OCB);
			if (landing != nullptr && TestLastFrame(item, STATUE_ANIM_LEAP_END))
			{
				item.Pose.Position = landing->Pose.Position;
				if (item.RoomNumber != landing->RoomNumber)
					ItemNewRoom(item.Index, landing->RoomNumber);

				item.ItemFlags[STATUE_ATTACK_FLAG] = STATUE_ATTACK_FIRE;
			}
		}
	}
}
