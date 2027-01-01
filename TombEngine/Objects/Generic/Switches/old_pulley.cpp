#include "framework.h"
#include "Objects/Generic/Switches/old_pulley.h"

#include "Game/Animation/Animation.h"
#include "Game/collision/collide_item.h"
#include "Game/control/control.h"
#include "Game/Hud/Hud.h"
#include "Game/items.h"
#include "Game/Lara/lara.h"
#include "Game/Lara/lara_basic.h"
#include "Game/Lara/lara_helpers.h"
#include "Game/Lara/lara_objects.h"
#include "Sound/sound.h"
#include "Specific/Input/Input.h"
#include "Specific/level.h"

using namespace TEN::Animation;
using namespace TEN::Hud;
using namespace TEN::Input;

// TombEngine 1.9 rewrote the pulley together with its animations: the object got five states, and the player's way out
// of the pull leads to a state of its own (198). Levels made before have an object with a single animation and a player
// whose way out leads to LS_IDLE, so with the new routine the player would pull for ever. These are the routines of
// 1.8.1. The pulls are counted in the player's animation, the object itself has the control of a common switch.

namespace TEN::Entities::Switches
{
	constexpr auto OLD_PULLEY_PULL_FRAME = 44;

	const ObjectCollisionBounds OldPulleyBounds =
	{
		GameBoundingBox(
			-CLICK(1), CLICK(1),
			0, 0,
			-BLOCK(0.5f), BLOCK(0.5f)
		),
		std::pair(
			EulerAngles(ANGLE(-10.0f), ANGLE(-30.0f), ANGLE(-10.0f)),
			EulerAngles(ANGLE(10.0f), ANGLE(30.0f), ANGLE(10.0f))
		)
	};
	const auto OldPulleyPos = Vector3i(0, 0, -148);

	// What the item flags of the old pulley hold.
	enum OldPulleyFlags
	{
		OneShot,
		Hidden,
		IsPulled,
		PullCount
	};

	bool UseOldPulley()
	{
		return (g_Level.MadeFor < MADE_FOR_1_9);
	}

	void InitializeOldPulley(short itemNumber)
	{
		auto& switchItem = g_Level.Items[itemNumber];

		switchItem.ItemFlags[OldPulleyFlags::PullCount] = switchItem.TriggerFlags;
		switchItem.TriggerFlags = abs(switchItem.TriggerFlags);

		if (switchItem.Status == ITEM_INVISIBLE)
		{
			switchItem.ItemFlags[OldPulleyFlags::Hidden] = 1;
			switchItem.Status = ITEM_NOT_ACTIVE;
		}
	}

	void CollisionOldPulley(short itemNumber, ItemInfo* laraItem, CollisionInfo* coll)
	{
		auto& player = GetLaraInfo(*laraItem);
		auto& switchItem = g_Level.Items[itemNumber];

		g_Hud.InteractionHighlighter.Test(*laraItem, switchItem);

		bool isMovingToSwitch = (player.Control.IsMoving && player.Context.InteractedItem == itemNumber);
		bool canGrab = (IsHeld(In::Action) &&
						laraItem->Animation.ActiveState == LS_IDLE &&
						laraItem->Animation.AnimNumber == LA_STAND_IDLE &&
						!laraItem->Animation.IsAirborne &&
						player.Control.HandStatus == HandStatus::Free);

		if (!canGrab && !isMovingToSwitch)
		{
			if (laraItem->Animation.ActiveState != LS_PULLEY)
				ObjectCollision(itemNumber, laraItem, coll);

			return;
		}

		// The pulley can be pulled from every side.
		short prevYOrient = switchItem.Pose.Orientation.y;
		switchItem.Pose.Orientation.y = laraItem->Pose.Orientation.y;

		if (TestLaraPosition(OldPulleyBounds, &switchItem, laraItem))
		{
			if (switchItem.ItemFlags[OldPulleyFlags::Hidden])
			{
				SayNo(laraItem->Pose.Position);
			}
			else if (MoveLaraPosition(OldPulleyPos, &switchItem, laraItem))
			{
				ResetPlayerFlex(laraItem);
				laraItem->Animation.AnimNumber = LA_PULLEY_GRAB;
				laraItem->Animation.ActiveState = LS_PULLEY;
				laraItem->Animation.FrameNumber = 0;

				player.Control.IsMoving = false;
				player.Control.HandStatus = HandStatus::Busy;
				player.Context.InteractedItem = itemNumber;

				AddActiveItem(itemNumber);
				switchItem.Status = ITEM_ACTIVE;
			}
			else
			{
				player.Context.InteractedItem = itemNumber;
			}
		}
		else if (isMovingToSwitch)
		{
			player.Control.IsMoving = false;
			player.Control.HandStatus = HandStatus::Free;
		}

		switchItem.Pose.Orientation.y = prevYOrient;
	}

	static void HandleOldPulleyPull(ItemInfo& playerItem)
	{
		auto& player = GetLaraInfo(playerItem);
		auto& switchItem = g_Level.Items[player.Context.InteractedItem];

		playerItem.Animation.TargetState = (IsHeld(In::Action) && switchItem.TriggerFlags) ? LS_PULLEY : LS_IDLE;

		if (playerItem.Animation.AnimNumber == LA_PULLEY_PULL &&
			playerItem.Animation.FrameNumber == OLD_PULLEY_PULL_FRAME &&
			switchItem.TriggerFlags && !switchItem.ItemFlags[OldPulleyFlags::Hidden])
		{
			switchItem.TriggerFlags--;

			if (switchItem.TriggerFlags)
			{
				if (switchItem.ItemFlags[OldPulleyFlags::IsPulled])
				{
					switchItem.ItemFlags[OldPulleyFlags::IsPulled] = 0;
					switchItem.Status = ITEM_DEACTIVATED;
				}
			}
			else
			{
				switchItem.Status = ITEM_DEACTIVATED;
				switchItem.ItemFlags[OldPulleyFlags::IsPulled] = 1;

				if (switchItem.ItemFlags[OldPulleyFlags::PullCount] >= 0)
				{
					switchItem.TriggerFlags = abs(switchItem.ItemFlags[OldPulleyFlags::PullCount]);
				}
				else
				{
					switchItem.ItemFlags[OldPulleyFlags::OneShot] = 1;
				}
			}
		}

		if (playerItem.Animation.AnimNumber == LA_PULLEY_RELEASE &&
			playerItem.Animation.FrameNumber == (GetAnimData(playerItem).EndFrameNumber - 1))
		{
			player.Control.HandStatus = HandStatus::Free;
		}
	}
}

// State:		LS_PULLEY (104)
// Collision:	lara_default_col()
void lara_as_pulley(ItemInfo* item, CollisionInfo* coll)
{
	lara_as_controlled_no_look(item, coll);

	if (TEN::Entities::Switches::UseOldPulley())
		TEN::Entities::Switches::HandleOldPulleyPull(*item);
}
