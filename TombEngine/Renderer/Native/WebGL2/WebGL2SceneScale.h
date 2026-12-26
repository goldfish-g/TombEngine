#pragma once

#ifdef SDL_PLATFORM_EMSCRIPTEN

#include <atomic>
#include <deque>
#include <vector>

#include <GLES3/gl3.h>

namespace TEN::Renderer::Native::WebGL2
{
    // Chooses the share of the screen's width and height the 3D scene is drawn at, so that a frame
    // is ready for every refresh of the display: all of it where the graphics chip has the time,
    // less where it hasn't, and more again once it has. A phone slows down as it gets warm, within
    // a minute, so what a scene needs isn't settled once. Texts, menus and the bars are always
    // drawn at the screen's size (see Renderer::SetDrawSize).
    //
    // It goes by the frames that came late while the chip was still at work on the one before. While
    // the chip is behind, the time of a frame is the chip's at full speed, and tells the size that
    // fits. How long it takes doesn't tell when there is time to spare: a phone lowers its clocks
    // until a frame just about fits, and showed the same 17 ms at sizes that took it 6 and 14. So
    // after a while without late frames it tries a size a little larger, too little to see, and goes
    // back at the second late frame. A size that was too much isn't tried again for a minute, then
    // two, up to 16.
    //
    // Where frames come no faster at a smaller size, it goes back, though not to all of the screen's: a scene
    // that is late at any size leaves a phone less to do with fewer pixels. In a level's first ten seconds a
    // phone took as long at any size, so it tries again, first after 3 seconds, then after ever longer pauses.
    //
    // Everything but GetScale(), GetSmallestScale() and StartLevel() belongs to the browser's main thread.
    class SceneScaleControl
    {
    private:
        struct Frame
        {
            double Interval	  = 0.0;   // Milliseconds since the frame before was shown.
            bool   IsChipBusy = false; // The chip was at work for most of a frame's time.
            bool   IsLate	  = false; // More than one and a half times what it should be, and the chip's doing.
        };

        struct Fence
        {
            GLsync Sync		 = nullptr;
            double Submitted = 0.0;
        };

        std::atomic<float> _scale		  = 1.0f; // What scenes are to be drawn at.
        std::atomic<float> _smallestScale = 1.0f;
        float			   _fixedScale	  = 0.0f; // Set by a page that measures; 0: none.
        float			   _chosenScale	  = 1.0f;
        float			   _heldScale	  = 1.0f; // The last one without trouble for a while.
        std::atomic<bool>  _isLevelNew	  = false;

        // The display.
        std::vector<double> _refreshes		 = {};
        double				_lastRefresh	 = 0.0;
        double				_displayTime	 = 0.0;			  // From one refresh to the next while the chip isn't busy.
        double				_frameTime		 = 1000.0 / 60.0; // What a frame may take.

        // The frames shown.
        std::deque<Frame> _frames		  = {}; // Since the scene's size changed or drawing paused.
        double			  _lastShown	  = 0.0;	 // By the display's time,
        double			  _lastRun		  = 0.0;	 // and when it was run.
        double			  _clockOffset	  = 1e300; // From the display's time to ours: the least there was.
        double			  _settledAt	  = 0.0; // Frames count from then on.
        double			  _steadyTime	  = 0.0; // Milliseconds of frames, less some for each late one.
        bool			  _hasScene		  = false; // The frame that runs draws the scene.
        float			  _drawnScale	  = 1.0f;

        // The graphics chip.
        std::deque<Fence> _fences		 = {};
        double			  _lastFinished	 = 0.0;
        double			  _lastChipTime	 = 0.0;
        double			  _chipTime		 = 0.0; // Smoothed.
        bool			  _isPolling	 = false;
        double			  _lastPoll		 = 0.0;

        // Changes.
        double _startedAt	   = 0.0; // The level's first scene, or whatever came after a longer pause.
        double _changedAt	   = 0.0;
        float  _scaleBefore	   = 1.0f;
        bool   _isTryingLarger = false;
        float  _limit		   = 1.0f; // None larger until then.
        double _limitUntil	   = 0.0;
        double _limitTime	   = 0.0;	// The next limit's.
        bool   _isCheckingGain = false; // Since the first of the smaller sizes tried in a row:
        float  _scaleToGain	   = 1.0f;	// what was drawn at before it,
        double _intervalToGain = 0.0;	// and how long a frame and the chip took then.
        double _chipTimeToGain = 0.0;
        double _noSmallerBefore = 0.0;
        double _noGainPause		= 0.0;	// The next one's.
        bool   _isCheckingLarger = false; // Whether the smaller one still brings something:
        double _intervalBefore	 = 0.0;	  // how long a frame took there.
        double _noCheckBefore	 = 0.0;
        double _checkPause		 = 0.0;	  // The next one's.

        void SetScale(float scale, double now, const char* reason);
        void SetLimit(float scale, double now);
        void PauseSmaller(double now);
        void GiveUpGain(double now);
        float GetFittingScale(double chipTime, double frameTime) const;
        void Reset(double now, double settleTime);
        void Evaluate(double now);
        void ForgetTries();
        void WatchDisplay(double refreshTime);
        void PollFences();
        double GetPendingChipTime(double now) const;

    public:
        // Counted for the page (TENWebGetFrameStat).
        int ChangeCount = 0;
        int LateByChip	 = 0; // Frames that came late, by what they waited for.
        int LateByEngine = 0;
        int LateByPage	 = 0;

        SceneScaleControl();

        float GetScale() const { return _scale.load(); }
        float GetSmallestScale() const { return _smallestScale.load(); }

        // The share that gives one pixel for each of the page's units, which the browser build drew
        // at before it used the screen's own pixels: never less than that.
        void SetSmallestScale(float scale);

        // What to begin with: the share an earlier run held (see GetHeldScale).
        void SetFirstScale(float scale);
        float GetHeldScale() const { return _heldScale; }

        // Has the scene drawn at that share whatever happens; 0 lets it choose again.
        void SetFixedScale(float scale);

        // The time a frame may take where the settings ask for fewer than 60 a second.
        void SetFrameTime(double milliseconds) { _frameTime = milliseconds; }

        // The next scene drawn is a new level's. A loading screen and a video show frames as well, so that
        // the frames alone don't tell.
        void StartLevel() { _isLevelNew = true; }

        // Called by the commands of a frame that draws the scene.
        void OnSceneDrawn(float scale);

        // Once per refresh of the display, after the frame was run, if there was one, and when the
        // engine had it ready. refreshTime: the display's own time for it. The browser may call later,
        // by more or less each time, so that a refresh left out wouldn't show.
        void OnRefresh(double now, double refreshTime, bool hasFrame, double readyTime);

        // The page draws frames in its own time.
        void Pause();

        double GetChipTime() const { return _chipTime; }
    };
}

#endif
