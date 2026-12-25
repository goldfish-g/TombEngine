#pragma once

// Arms Race (level 3457 on TRCustoms), by JesseG (wolfcheese).
//
// The game ran on a TombEngine 1.0.0 its author had changed. This folder holds the changes its level uses,
// adapted to this version of the engine. Their code: https://github.com/wolfcheese/ArmsRace, published there
// in 2022 without a licence file; used here with credit.
//
// Nothing in this folder does anything until a game's scripts call TEN.Flow.EnableArmsRace(), which only
// the converted Arms Race does. The rest of the engine reaches it through the few functions below.

#include "Math/Math.h"

namespace sol { class state; }

struct AI_INFO;
struct CollisionInfo;
struct ItemInfo;
struct LaraInfo;
struct WeaponInfo;
enum class GameStatus;
enum class LaraWeaponType : int;
enum class SoundTrackType;

namespace TEN::ArmsRace
{
	// How long the two timed powers last, in game frames.
	constexpr auto FREEZE_FRAME_COUNT	= 127;
	constexpr auto ANTIGRAV_FRAME_COUNT = 800;

	// ItemFlags slot the author keeps the state of flames, nodes and enemies in. A flame emitter with a
	// negative value is out and stays out until a crossbow bolt lights it.
	constexpr auto STATE_FLAG = 7;

	// How fast the screen flash of a power fades.
	constexpr auto FLASH_SPEED = 0.06f;

	// OCBs of the nodes, which are invisible ID_LARA_DOUBLE enemies.
	constexpr auto NODE_TELEPORT_ASLEEP = -3; // Teleport node Lara hasn't touched yet.
	constexpr auto NODE_TELEPORT		= 3;
	constexpr auto NODE_ICE				= 4;
	constexpr auto NODE_ANTIGRAV		= 5;

	extern bool Enabled;
	extern int	FreezeTimer;	// Counts down while the shotgun's time stop can't be used again.
	extern int	AntiGravTimer;	// Counts down while Lara falls slowly.
	extern int	BossItemNumber; // Enemy whose health is shown, or NO_VALUE.

	// Set-up

	void Enable(sol::state& lua);
	void Reset();
	void Update();
	void InitializeObjects();

	// Player

	float GetGravityMultiplier(float verticalVel);
	void  EmptyHands(ItemInfo& laraItem);
	int	  GetAmmoPickupCount(GAME_OBJECT_ID objectID, int count);
	void  HandleWeaponPickup(LaraInfo& player, LaraWeaponType weaponType, GAME_OBJECT_ID ammoID, bool isNew);
	bool  IsAimingWithLasersight(const ItemInfo& laraItem);
	void  PushOntoSlope(ItemInfo& laraItem);
	bool  TryLadderToMonkeySwing(ItemInfo& item);
	bool  TryMonkeySwingToLadder(ItemInfo& item, CollisionInfo& coll);

	// Frozen items

	bool SkipFrozenItem(ItemInfo& item);

	// Weapons

	bool IsFreeShot(const ItemInfo& laraItem);
	bool CanTargetCreature(const ItemInfo& item, LaraWeaponType weaponType);
	void FindObjectTargets(const ItemInfo& laraItem, const WeaponInfo& weapon, const GameVector& origin, unsigned int& targetCount,
						   ItemInfo*& closestItem, float& closestDistance, short& closestHeadingAngle);
	int	 GetTargetHeightOffset(const ItemInfo& item);
	void HandleWeaponHit(LaraWeaponType weaponType, ItemInfo& target);
	bool IgniteFires(ItemInfo& projectile, const Vector3i& prevPos, bool hasHit);
	bool IsNode(const ItemInfo& item);
	bool IsNodeInTheWay(const ItemInfo& item);
	bool IsIgnoredByProjectile(const ItemInfo& projectile, const ItemInfo& item);

	// Rooms with two states

	int	 GetFlipNumber(int roomNumber);
	bool IsRoomFlipped(int roomNumber);

	// Objects

	void CollideElectricWires(ItemInfo& item);
	bool IsPlatformSwitch(const ItemInfo& item);
	bool TriggerPlatformSwitch(ItemInfo& item);
	void SetNodeDrawn(int itemNumber);

	// Look

	void InitializeLevel();
	bool IsItemHidden(const ItemInfo& item);
	bool IsStaticHidden(int slot);
	bool IsRoomHidden(int cameraRoomNumber, int roomNumber);
	const std::vector<int>& GetExtraRooms(int cameraRoomNumber);
	bool IsWaterDrawn(int roomFlags);

	// Enemies

	void InitializeEnemies();
	void SetBoss(const ItemInfo& item, bool isReplacing);
	int	 GetVisibilityMultiplier();
	void HandlePlayerShot(ItemInfo& item);
	bool TeleportToNode(ItemInfo& item, const ItemInfo& enemy);

	bool IsSpecialBaddy(const ItemInfo& item);
	bool IsCrouchingBaddy(const ItemInfo& item);
	bool IsBaddyResting(const ItemInfo& item);
	bool IsBaddyMovingOn(const ItemInfo& item);
	bool IsBaddyWaiting(const ItemInfo& item);
	bool UpdateBaddy(ItemInfo& item);

	bool HasSasTarget(const ItemInfo& item);
	bool IsSasTeleporting(const ItemInfo& item);
	void UpdateSas(ItemInfo& item);

	Pose GetDemigodMissilePose(const ItemInfo& item, const Pose& pose);
	int	 GetDemigodMissileSpeedMultiplier();
	bool IsDemigodShotFrame(const ItemInfo& item);

	bool IsStatueBurning(const ItemInfo& item);
	void InitializeStatue(ItemInfo& item);
	bool IsStatuePartBroken(ItemInfo& item, int meshIndex);
	bool BeginStatueUpdate(ItemInfo& item);
	void EndStatueUpdate(ItemInfo& item, const AI_INFO& ai);

	// Screens

	void DrawHud(bool canDrawBars);
	void ShowSecondsLeft(const ItemInfo& item);
	void UpdateSecondsLeft();

	extern char OnlyAmmoType; // Selected ammo of a weapon with one kind, always 0.

	void InitializeInventory();
	void DrawCompass(const ItemInfo& laraItem);

	bool	   HasEndScreen();
	GameStatus RunEndScreen();
	void	   DrawGameOverMenu();

	void OpenLanguageMenu();
	void HandleLanguageMenu();
	void DrawLanguageOption(int y);
	void DrawLanguageMenu();

	// Languages

	void			   LoadLanguage();
	void			   AddFrenchPicture(const std::string& path, const std::string& frenchPath);
	std::string		   GetPicturePath(const std::string& path);
	const char*		   GetLogoPath();
	const std::string& GetTranslation(const std::vector<std::string>& strings);

	// Music

	void		   InitializeTracks(int& secretTrackIndex);
	float		   GetBackgroundMusicDamp(float damp);
	SoundTrackType GetAmbientTrackType(bool isTitle);
}

// For the parts of the engine that are in no namespace.
namespace ArmsRace = TEN::ArmsRace;
