#include "framework.h"
#include "Game/effects/old_weather.h"

#include "Game/camera.h"
#include "Game/collision/collide_room.h"
#include "Game/collision/Point.h"
#include "Game/room.h"
#include "Math/Math.h"
#include "Specific/level.h"

using namespace TEN::Collision::Point;
using namespace TEN::Math;

namespace TEN::Effects::Environment
{
	constexpr auto OLD_SPAWN_DENSITY	  = 32;
	constexpr auto OLD_PARTICLE_COUNT_MAX = 2048;
	constexpr auto OLD_SPAWN_HEIGHT		  = BLOCK(4);

	// 1.10 made rain longer, wider far away and spread it farther.
	static bool IsLongRain()
	{
		return (g_Level.MadeFor >= MADE_FOR_1_10);
	}

	// 1.9 drew every drop and flake as a cluster; since 1.9.2 a level has to ask for it.
	static int GetClusterSize(const ScriptInterfaceLevel& level)
	{
		if (g_Level.MadeFor < MADE_FOR_1_9 || (g_Level.MadeFor >= MADE_FOR_1_9_2 && !level.GetWeatherClustering()))
			return 1;

		int clusterSize = level.GetWeatherStrength() * WEATHER_PARTICLE_CLUSTER_MULT;
		return (level.GetWeatherType() == WeatherType::Snow) ? (clusterSize / 2) : clusterSize;
	}

	float GetOldWeatherRange(WeatherType type)
	{
		return (type == WeatherType::Rain && IsLongRain()) ? WEATHER_SPAWN_DIST_RAIN : COLLISION_CHECK_DISTANCE;
	}

	void SpawnOldWeather(std::vector<WeatherParticle>& particles, const ScriptInterfaceLevel& level)
	{
		bool  isSnow = (level.GetWeatherType() == WeatherType::Snow);
		float strength = level.GetWeatherStrength();

		int density = OLD_SPAWN_DENSITY * strength;
		if (isSnow)
			density *= 2;

		if (density <= 0)
			return;

		float range = isSnow ? WEATHER_SPAWN_DIST_SNOW : (IsLongRain() ? WEATHER_SPAWN_DIST_RAIN : WEATHER_SPAWN_DIST_OTHER);

		for (int i = 0; i <= density && particles.size() < OLD_PARTICLE_COUNT_MAX; i++)
		{
			// Every distance is as likely as any other, so it falls more densely near the camera.
			float radius = Random::GenerateInt(0, range);
			short angle = Random::GenerateAngle();

			auto pos = Vector3i(
				Camera.pos.x + (int)(phd_cos(angle) * radius),
				Camera.pos.y - Random::GenerateInt(0, OLD_SPAWN_HEIGHT - 1),
				Camera.pos.z + (int)(phd_sin(angle) * radius));

			int roomNumber = IsRoomOutside(pos.x, pos.y, pos.z);
			if (roomNumber == NO_VALUE || (g_Level.Rooms[roomNumber].flags & (ENV_FLAG_WATER | ENV_FLAG_SWAMP)))
				continue;

			auto pointColl = GetPointCollision(pos, roomNumber);
			if (pointColl.GetCeilingHeight() >= pos.y && !pointColl.GetSector().GetNextRoomNumber(pos, false).has_value())
				continue;

			auto part = WeatherParticle();

			if (isSnow)
			{
				part.Size = Random::GenerateFloat(SNOW_SIZE_MAX / 3, SNOW_SIZE_MAX);
				part.Velocity.y = Random::GenerateFloat(SNOW_VELOCITY_MAX / 4, SNOW_VELOCITY_MAX) * (part.Size / SNOW_SIZE_MAX);
				part.Life = (SNOW_VELOCITY_MAX / 3) + ((SNOW_VELOCITY_MAX / 2) - ((int)part.Velocity.y >> 2));
			}
			else
			{
				float sizeMax = IsLongRain() ? RAIN_SIZE_MAX : (RAIN_SIZE_MAX / 2);
				float life = IsLongRain() ? RAIN_VELOCITY_MAX : (RAIN_VELOCITY_MAX * 2);

				part.Size = Random::GenerateFloat(sizeMax / 2, sizeMax);
				part.Velocity.y = Random::GenerateFloat(RAIN_VELOCITY_MAX / 2, RAIN_VELOCITY_MAX) * (part.Size / sizeMax) * std::clamp(strength, 0.6f, 1.0f);
				part.Life = life - part.Velocity.y;
				part.BaseColor.x = 0.8f; // Light blue tint.
			}

			part.Velocity.x = Random::GenerateFloat(WEATHER_PARTICLE_HORIZONTAL_VELOCITY / 2, WEATHER_PARTICLE_HORIZONTAL_VELOCITY);
			part.Velocity.z = Random::GenerateFloat(WEATHER_PARTICLE_HORIZONTAL_VELOCITY / 2, WEATHER_PARTICLE_HORIZONTAL_VELOCITY);

			part.UniqueID = (int)particles.size();
			part.ClusterSize = GetClusterSize(level);
			part.Type = level.GetWeatherType();
			part.RoomNumber = roomNumber;
			part.Position = pos.ToVector3();
			part.StartLife = part.Life;
			part.Strength = strength;
			part.Enabled = true;

			particles.push_back(part);
		}
	}

	void DriftOldWeather(WeatherParticle& part, float strength, int windX, int windZ)
	{
		if (part.Type == WeatherType::Snow)
		{
			// The wind carries snow, in every room.
			auto drift = [](float& velocity, int wind)
			{
				if (velocity < (wind * 4))
				{
					velocity += Random::GenerateFloat(0.5f, 2.5f);
				}
				else if (velocity > (wind * 4))
				{
					velocity -= Random::GenerateFloat(0.5f, 2.5f);
				}
			};

			drift(part.Velocity.x, windX);
			drift(part.Velocity.z, windZ);

			if (part.Velocity.y < (part.Size / 2))
				part.Velocity.y += part.Size / 5.0f;
		}
		else if (part.Type == WeatherType::Rain)
		{
			// Rain only trembles.
			auto tremble = [](float& velocity, int random)
			{
				if (random != 3)
					velocity = std::clamp(velocity + (random - 1), -4.0f, 4.0f);
			};

			int random = Random::GenerateInt();
			tremble(part.Velocity.x, random & 3);
			tremble(part.Velocity.z, (random >> 2) & 3);

			if (part.Velocity.y < (part.Size * 2 * std::clamp(strength, 0.6f, 1.0f)))
				part.Velocity.y += part.Size / 5.0f;
		}
	}
}
