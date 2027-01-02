#pragma once

#include "Game/effects/weather.h"

namespace TEN::Effects::Environment
{
	// Rain and snow of levels made before 2.0, as the version they were made for had them:
	// how many drops and flakes there are, where they begin, how long they live and how they drift.

	void  SpawnOldWeather(std::vector<WeatherParticle>& particles, const ScriptInterfaceLevel& level);
	void  DriftOldWeather(WeatherParticle& part, float strength, int windX, int windZ);
	float GetOldWeatherRange(WeatherType type);
}
