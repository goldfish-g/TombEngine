#pragma once

struct CollisionInfo;
struct ItemInfo;

// The pulley as it was up to TombEngine 1.8.1, for levels made for those versions.

namespace TEN::Entities::Switches
{
	bool UseOldPulley();

	void InitializeOldPulley(short itemNumber);
	void CollisionOldPulley(short itemNumber, ItemInfo* laraItem, CollisionInfo* coll);
}
