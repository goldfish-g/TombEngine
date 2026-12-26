#pragma once
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <deque>
#include <string>
#include <vector>
#include <functional>
enum class LogLevel { Info };
void Line(double percentAfter, double percentBefore, const std::string& reason, double ms, double chip);
namespace fmt { inline std::string format(const char*, float a, float b, const char* r, double m, double c) { Line(a, b, r, m, c); return ""; } }
inline void TENLog(const std::string&, LogLevel) {}
