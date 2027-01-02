#include "framework.h"
#include "Game/control/old_los.h"

#include "Game/collision/collide_room.h"
#include "Game/room.h"
#include "Math/Math.h"

// TombEngine 1.9 tests a line of sight against the exact planes of floors and ceilings. Before, the line was looked at
// only where it crosses the border of a square, once along each axis, and a single one of these places behind a floor,
// a ceiling or a wall ended it. Lens flares which the author saw hidden would shine through with the new test.
// This is the test of 1.8.1, without the parts which shorten the line for other callers.

// Rooms crossed by the last tested line, for ObjectOnLOS2().
extern std::vector<int> LosRoomNumbers;

static bool TestOldLineAlongAxis(const GameVector& origin, const GameVector& target, bool isXAxis, short& roomNumber)
{
	int dist = isXAxis ? (target.x - origin.x) : (target.z - origin.z);
	if (dist == 0)
		return true;

	int slopeX = BLOCK(target.x - origin.x) / dist;
	int slopeY = BLOCK(target.y - origin.y) / dist;
	int slopeZ = BLOCK(target.z - origin.z) / dist;

	roomNumber = origin.RoomNumber;
	LosRoomNumbers.clear();
	LosRoomNumbers.push_back(roomNumber);

	auto isInsideRoom = [&](int x, int y, int z)
	{
		auto* sector = GetFloor(x, y, z, &roomNumber);
		if (roomNumber != LosRoomNumbers.back())
			LosRoomNumbers.push_back(roomNumber);

		return (y <= GetFloorHeight(sector, x, y, z) && y >= GetCeiling(sector, x, y, z));
	};

	// Start from first square border on the way.
	int sign = (dist < 0) ? -1 : 1;
	int start = isXAxis ? origin.x : origin.z;
	int border = (sign < 0) ? (start & ~WALL_MASK) : (start | WALL_MASK);

	int x = origin.x + (((border - start) * slopeX) / BLOCK(1));
	int y = origin.y + (((border - start) * slopeY) / BLOCK(1));
	int z = origin.z + (((border - start) * slopeZ) / BLOCK(1));

	while (isXAxis ? ((target.x - x) * sign > 0) : ((target.z - z) * sign > 0))
	{
		// Test both sides of border.
		if (!isInsideRoom(x, y, z) ||
			!isInsideRoom(x + (isXAxis ? sign : 0), y, z + (isXAxis ? 0 : sign)))
		{
			return false;
		}

		x += slopeX * sign;
		y += slopeY * sign;
		z += slopeZ * sign;
	}

	return true;
}

bool OldLOS(const GameVector& origin, const GameVector& target)
{
	bool isXAxisFirst = (abs(target.z - origin.z) > abs(target.x - origin.x));
	short roomNumber = origin.RoomNumber;

	if (!TestOldLineAlongAxis(origin, target, isXAxisFirst, roomNumber) ||
		!TestOldLineAlongAxis(origin, target, !isXAxisFirst, roomNumber))
	{
		return false;
	}

	auto* sector = GetFloor(target.x, target.y, target.z, &roomNumber);
	return (target.y <= GetFloorHeight(sector, target.x, target.y, target.z) &&
		target.y >= GetCeiling(sector, target.x, target.y, target.z));
}
