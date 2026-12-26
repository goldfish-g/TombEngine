#include "framework.h"
#include "Game/ArmsRace/ArmsRace.h"

// Arms Race (level 3457 on TRCustoms), by JesseG (wolfcheese): what its scripts call that TombEngine doesn't have.
// Adapted from https://github.com/wolfcheese/ArmsRace, published there in 2022 without a licence file; used
// here with credit. Runs only for a game whose scripts turn it on (see ArmsRace.h).

#include "Game/items.h"
#include "Game/Lara/lara.h"
#include "Game/Lara/lara_fire.h"
#include "Game/Lara/lara_helpers.h"
#include "Game/Setup.h"
#include "Scripting/Include/Flow/ScriptInterfaceFlowHandler.h"
#include "Scripting/Internal/ReservedScriptNames.h"
#include "Scripting/Internal/TEN/Flow/Level/FlowLevel.h"
#include "Scripting/Internal/TEN/Objects/Moveable/MoveableObject.h"
#include "Scripting/Internal/TEN/Objects/Sink/SinkObject.h"
#include "Scripting/Internal/TEN/Types/Vec3/Vec3.h"
#include "Specific/level.h"

using namespace TEN::Math;

namespace TEN::ArmsRace
{
	using ScriptSink = TEN::Scripting::Objects::Sink;

	static ItemInfo& GetItem(const Moveable& mov)
	{
		return g_Level.Items[mov.GetIndex()];
	}

	// Item flags are counted from 1 here.
	static bool IsItemFlagIndex(int index)
	{
		return (index >= 1 && index <= ITEM_FLAG_COUNT);
	}

	static int GetItemFlagAt(const Moveable& mov, int index)
	{
		return (IsItemFlagIndex(index) ? GetItem(mov).ItemFlags[index - 1] : 0);
	}

	static void SetItemFlagAt(Moveable& mov, int value, int index)
	{
		if (IsItemFlagIndex(index))
			GetItem(mov).ItemFlags[index - 1] = (short)value;
	}

	static void SetHitStatus(Moveable& mov, bool value)
	{
		GetItem(mov).HitStatus = value;
	}

	static void SetTargetState(Moveable& mov, int state)
	{
		GetItem(mov).Animation.TargetState = state;
	}

	static void SetTimer(Moveable& mov, int value)
	{
		GetItem(mov).Timer = value;
	}

	// Puts away what the player holds and gives them another weapon, or none. Only the pistol is left in the
	// hand: the scenes that use it have an animation of their own.
	static void SetWeapon(Moveable& mov, int weaponType)
	{
		auto& item = GetItem(mov);
		if (!item.IsLara())
			return;

		auto& player = GetLaraInfo(item);
		auto type = (LaraWeaponType)weaponType;

		player.Control.Weapon.GunType =
		player.Control.Weapon.RequestGunType =
		player.Control.Weapon.LastGunType = type;
		player.Control.HandStatus = HandStatus::Free;
		InitializeNewWeapon(item);

		item.Model.MeshIndex[LM_LHAND] = ::Objects[ID_LARA_SKIN].meshIndex + LM_LHAND;
		item.Model.MeshIndex[LM_RHAND] = ::Objects[ID_LARA_SKIN].meshIndex + LM_RHAND;

		if (type == LaraWeaponType::Pistol)
		{
			item.Model.MeshIndex[LM_LHAND] = ::Objects[GetWeaponObjectMeshID(item, type)].meshIndex + LM_LHAND;
			player.Control.Weapon.HolsterInfo.LeftHolster =
			player.Control.Weapon.HolsterInfo.RightHolster =
			player.Control.Weapon.HolsterInfo.BackHolster = HolsterSlot::Empty;
		}
	}

	// Pulls the player towards the sink, wherever they are.
	static void MovePlayerToSink(const ScriptSink& scriptSink)
	{
		auto& player = GetLaraInfo(*LaraItem);
		auto name = scriptSink.GetName();

		for (const auto& sink : g_Level.Sinks)
		{
			if (sink.Name != name)
				continue;

			auto& pull = player.Context.WaterCurrentPull;
			short headingAngle = Geometry::GetOrientToPoint(LaraItem->Pose.Position.ToVector3(), sink.Position).y;

			pull.x += ((sink.Strength * BLOCK(1) * phd_sin(headingAngle)) - pull.x) / 16;
			pull.z += ((sink.Strength * BLOCK(1) * phd_cos(headingAngle)) - pull.z) / 16;

			LaraItem->Pose.Position.y += ((int)sink.Position.y - LaraItem->Pose.Position.y) >> 4;
		}
	}

	void Enable(sol::state& lua)
	{
		// The inventory's tables are reset before the scripts are read again, after each level.
		InitializeInventory();

		if (Enabled)
			return;

		Enabled = true;
		Reset();
		LoadLanguage();

		sol::table objects = lua[ScriptReserved_TEN]["Objects"];

		sol::usertype<Moveable> moveable = objects[ScriptReserved_Moveable];
		moveable.set_function("GetItemFlagAt", &GetItemFlagAt);
		moveable.set_function("SetItemFlagAt", &SetItemFlagAt);
		moveable.set_function("SetHitStatus", &SetHitStatus);
		moveable.set_function("SetTargetState", &SetTargetState);
		moveable.set_function("SetTimer", &SetTimer);
		moveable.set_function("SetWeapon", &SetWeapon);

		sol::usertype<ScriptSink> sink = objects[ScriptReserved_Sink];
		sink.set_function("MoveLara", &MovePlayerToSink);

		// The scripts name the English and the French version of a picture, the level's one after the other.
		sol::table flow = lua[ScriptReserved_TEN][ScriptReserved_Flow];
		sol::usertype<Level> level = flow["Level"];
		level["loadScreenFileFR"] = sol::property([](const Level& level) { return std::string(); }, [](Level& level, const std::string& path)
		{
			AddFrenchPicture(level.LoadScreenFileName, path);
		});

		flow.set_function(ScriptReserved_SetIntroImagePath, [](const std::string& path, const std::string& frenchPath)
		{
			g_GameFlow->IntroImagePath = path;
			AddFrenchPicture(path, frenchPath);
		});

		// TombEngine 1.0.0 limited every level's view distance to this. The levels here ask for the same distance.
		flow.set_function("SetFarView", [](int distance) {});
	}
}
