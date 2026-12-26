// The control of the 3D scene's size (WebGL2SceneScale.cpp) against a simulated display and chip.
#include "framework.h"
#include "Renderer/Native/WebGL2/WebGL2SceneScale.h"
#include <map>
#include <random>
using namespace TEN::Renderer::Native::WebGL2;
struct FenceT { double End; };
static double Now = 0; static double LastGpuEnd = 0; static int Changes = 0; static bool Verbose = true; static int Seed = 2;
static std::multimap<double, std::pair<void (*)(void*), void*>> Timers;
double emscripten_get_now() { return Now; }
void emscripten_async_call(void (*f)(void*), void* a, int ms) { Timers.emplace(Now + std::max(ms, 4), std::make_pair(f, a)); }
GLsync glFenceSync(GLenum, int) { return new FenceT{ LastGpuEnd + 1.0 }; } // Noticed a little late.
void glDeleteSync(GLsync s) { delete s; }
void glGetSynciv(GLsync s, GLenum, GLsizei, GLsizei*, GLint* v) { *v = (Now >= s->End) ? GL_SIGNALED : GL_UNSIGNALED; }
void Line(double a, double b, const std::string& r, double ms, double chip) { Changes++; if (Verbose) printf("    %6.1f s  %3.0f -> %3.0f  %-32s %5.1f ms, chip %5.1f\n", Now / 1000, b, a, r.c_str(), ms, chip); }

struct Case {
  const char* Name; double Fixed, Pixels;   // The chip's ms for a frame at full clocks: Fixed + Pixels * scale^2.
  double Engine;                            // The engine's ms for a frame.
  std::function<double(double)> Slower;     // Of the chip, by seconds.
  double Refresh = 60; bool Lazy = true;    // Lazy: the chip lowers its clocks until it is busy 85 % of the time.
  double Seconds = 300; double Hiccups = 0; // Hiccups: share of frames in which a script holds up the page.
  double Start = 0;                         // More ms in a level's first two seconds, whatever the size: shaders used for the first time.
  double Shared = 0;                        // Something else uses the chip a third of the time: this share more for a frame then.
  double Before = 0;                        // Seconds of videos and loading before the level, the first two without a frame.
  double Halved = 0;                        // The level's first seconds, in which the browser asks for every second frame only.
};
static void Run(const Case& c)
{
  printf("%s\n", c.Name);
  Now = LastGpuEnd = 0; Timers.clear(); Changes = 0;
  SceneScaleControl control; control.SetSmallestScale(0.381f);
  std::mt19937 rng(Seed - 1); std::uniform_real_distribution<double> U(0, 1);
  std::deque<double> inChip; double ready = 0, drawn = 1, interval = 1000 / 60.0, lastShown = 0, clock = 1; int coming = 0; float target = 1; int late = 0, lateFrom = 0; double recorded = 0;
  std::mt19937 others(Seed); double othersUntil = 0; bool isShared = false;
  double refresh = 1000 / c.Refresh, sum = 0; int frames = 0; std::string row;
  std::vector<double> worst; double printed = 0; bool hasLevel = false;
  for (long tick = 1; tick * refresh < c.Seconds * 1000; tick++) {
    double t = tick * refresh;
    bool held = U(rng) < c.Hiccups;
    double level = t - c.Before * 1000;
    if (level >= 0 && level < c.Halved * 1000 && tick % 2) continue;
    if (level >= 0 && !hasLevel) { hasLevel = true; control.StartLevel(); }
    if (t - printed >= 10000) { char b[40]; snprintf(b, 40, "%d@%.0f ", (int)std::lround(frames / (t - printed) * 1000), drawn * 100); row += b; frames = 0; printed = t; }
    while (!held && !Timers.empty() && Timers.begin()->first <= t) { auto it = Timers.begin(); Now = it->first; auto f = it->second; Timers.erase(it); f.first(f.second); }
    Now = t + U(rng) * 6; // The browser calls later, by more or less.
    if (held) Now += 20;
    while (!inChip.empty() && inChip.front() <= Now) inChip.pop_front();
    if (inChip.size() >= 2) continue; // The browser waits for the chip.
    double wasReady = ready;
    bool has = Now >= ready && Now - lastShown >= 1000 / 60.0 - refresh / 2;
    if (level < 0) {
      has = has && (lastShown == 0 || t > 2000);
      if (has) { lastShown = Now; LastGpuEnd = std::max(LastGpuEnd, Now) + 2; inChip.push_back(LastGpuEnd); }
      control.OnRefresh(Now, t, has, wasReady);
      continue;
    }
    if (has) {
      // The frame after next is the first of a new size.
      if (control.GetScale() != target) { target = control.GetScale(); coming = 2; }
      if (coming > 0 && --coming == 0) drawn = target;
      control.OnSceneDrawn((float)drawn);
      double cost = (c.Fixed + c.Pixels * drawn * drawn) * c.Slower(level / 1000) + (level < 2000 ? c.Start : 0.0);
      if (t >= othersUntil) { isShared = others() % 3 == 0; othersUntil = t + 300 + others() % 900; }
      if (isShared) cost *= 1 + c.Shared;
      if (Now - lastShown > 25 && lastShown > 0) { late++; lateFrom += level > 10000 ? 1 : 0; }
      interval = interval * 0.95 + (Now - lastShown) * 0.05; lastShown = Now;
      double wanted = c.Lazy ? std::max(1.0, 0.85 * interval / cost) : 1.0;
      clock = clock * 0.97 + std::min(wanted, 3.0) * 0.03;
      double took = cost * std::max(1.0, std::min(clock, wanted)) * (0.95 + 0.1 * U(rng));
      LastGpuEnd = std::max(LastGpuEnd, Now + 2) + took; inChip.push_back(LastGpuEnd);
      // The engine records the frame after this one meanwhile, and hands it over once this one is run.
      ready = std::max(Now + 1, recorded);
      recorded = ready + c.Engine * (0.8 + 0.4 * U(rng)) * (U(rng) < 0.05 ? 1.8 : 1.0); frames++;
    }
    control.OnRefresh(Now, t, has, wasReady);
  }
  printf("  every 10 s, fps@size: %s\n  changes: %d, late frames: %d, %d of them after 10 s\n", row.c_str(), Changes, late, lateFrom);
}
// The first number is the case to run, none for all; the second another sequence of what is by chance.
int main(int argc, char** argv)
{
  int only = argc > 1 ? atoi(argv[1]) : 0, number = 0;
  Seed = argc > 2 ? atoi(argv[2]) : Seed;
  auto Run = [&](const Case& c) { if (++number == only || only == 0) ::Run(c); };
  auto one = [](double) { return 1.0; };
  auto heat = [](double s) { return 1 + 0.4 * std::clamp((s - 20) / 60, 0.0, 1.0); };
  auto cools = [](double s) { return s < 100 ? 1.5 : 1.0; };
  auto phone = [](double s) { return (s < 1.5 ? 1.5 : 1.0) * (1 + 0.2 * std::clamp((s - 20) / 60, 0.0, 1.0)); };
  // What a Galaxy Z Fold7 took for them, flat out at three sizes; 20 % more once it is warm.
  Run({ "Phone: Black Archive (7.8 ms)", 2.1, 5.7, 5, phone, 60, true, 600 });
  Run({ "Phone: Idol of Creation (15.4 ms)", 3.9, 11.5, 8, phone, 60, true, 600 });
  Run({ "Phone: Croft Manor (22.7 ms)", 5.4, 17.3, 10, phone, 60, true, 600 });
  // 44 frames a second at the screen's size, and as slow at first with half the pixels. How its time divides is a guess.
  Run({ "Phone: Postcard from Malta (22.9 ms)", 9, 13.9, 12, one, 60, true, 600, 0, 14 });
  Run({ "the same, if most of it goes by its draws", 17, 5.9, 12, one, 60, true, 600, 0, 14 });
  Run({ "Postcard from Malta on a busy machine", 10.5, 12, 10, one, 60, true, 600, 0.04, 14, 0.3 });
  Run({ "Room to spare (12 ms)", 3, 9, 6, one });
  Run({ "Just too much (18 ms)", 4, 14, 6, one });
  Run({ "Idol of Creation (27 ms)", 6, 21, 8, one });
  Run({ "the same, getting warm", 6, 21, 8, heat });
  Run({ "Croft Manor (32 ms)", 8, 24, 10, one });
  Run({ "Half the clocks, then recovering", 6, 14, 8, cools });
  Run({ "Held up by the engine (28 ms), chip idle", 3, 8, 28, one });
  Run({ "Held up by the engine (22 ms), chip lazy", 3, 8, 22, one, 60, true, 1200 });
  Run({ "Held up by the chip, the engine hardly faster", 5, 16, 13, one });
  Run({ "Too many draws: no size helps", 24, 6, 8, one, 60, true, 1200 });
  Run({ "120 Hz display, 27 ms", 6, 21, 8, one, 120 });
  Run({ "120 Hz display, room to spare", 3, 9, 6, one, 120 });
  Run({ "Scripts hold up 3 % of the frames", 3, 9, 6, one, 60, true, 300, 0.03 });
  Run({ "Scripts hold up 8 % of the frames", 3, 9, 6, one, 60, true, 300, 0.08 });
  Run({ "Idol of Creation, scripts hold up 3 %", 6, 21, 8, one, 60, true, 300, 0.03 });
  Run({ "A display that saves power (30 Hz), 8 ms", 2, 6, 6, one, 30 });
  // The phone run of 2026-12-26, 13:44: 33 ms at any size for ten seconds, then 21.4 at the screen's size, and 24.4 after a minute.
  // How its time divides isn't known, so once each way.
  auto recorded = [](double s) { return 1 + 0.14 * std::clamp((s - 20) / 40, 0.0, 1.0); };
  Run({ "Phone, recorded: Postcard from Malta (21.4 ms), if most goes by its pixels", 6.4, 15, 11.5, recorded, 60, true, 300, 0, 0, 0, 7.5, 10 });
  Run({ "the same, if most of it goes by its draws", 18, 3.4, 11.5, recorded, 60, true, 300, 0, 0, 0, 7.5, 10 });
  Run({ "the same, if all of it goes by its draws", 21.4, 0, 11.5, recorded, 60, true, 600, 0, 0, 0, 7.5, 10 });
  Run({ "On the edge (15.6 ms at 85 %)", 4, 16, 6, [](double s) { return 1 + 0.06 * std::sin(s / 7); }, 60, true, 900 });
}
