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
    // drawn at the screen's size (see Renderer::SceneSurfaces).
    //
    // It goes by the frames that came late while the chip was still at work on the one before. How
    // long the chip takes doesn't tell when there is time to spare: a phone lowers its clocks until
    // a frame just about fits. So after a while without late frames it tries the next larger size,
    // goes back at the first sign of trouble, and waits longer before each new try.
    //
    // Everything but GetScale() and GetSmallestScale() belongs to the browser's main thread.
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

        std::atomic<float> _scale		  = 1.0f;
        std::atomic<float> _smallestScale = 1.0f;
        float			   _fixedScale	  = 0.0f; // Set by a page that measures; 0: none.
        std::vector<float> _scales		  = { 1.0f };
        int				   _index		  = 0;

        // The display.
        std::vector<double> _refreshes		 = {};
        double				_lastRefresh	 = 0.0;
        double				_displayTime	 = 0.0;			  // From one refresh to the next while the chip isn't busy.
        double				_frameTime		 = 1000.0 / 60.0; // What a frame may take.

        // The frames shown.
        std::deque<Frame> _frames		  = {}; // Since the scene's size changed or drawing paused.
        double			  _lastShown	  = 0.0;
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
        double _changedAt		 = 0.0;
        int	   _indexBefore		 = 0;
        bool   _isTryingLarger	 = false;
        bool   _isCheckingGain	 = false; // Since the first of the smaller sizes tried in a row:
        int	   _indexToGain		 = 0;	  // what was drawn at before it,
        double _intervalToGain	 = 0.0;	  // and how long a frame took then.
        double _waitForLarger	 = 0.0;	  // Steady milliseconds before a larger size is tried.
        double _noSmallerBefore	 = 0.0;
        double _noGainPause		 = 0.0;

        void SetIndex(int index, double now, const char* reason);
        void Reset(double now, double settleTime);
        void Evaluate(double now);
        void ForgetTries();
        void WatchDisplay(double now);
        void PollFences();
        double GetPendingChipTime(double now) const;

    public:
        // Counted for the page (TENWebGetFrameStat).
        int ChangeCount = 0;

        SceneScaleControl();

        float GetScale() const { return _scale.load(); }
        float GetSmallestScale() const { return _smallestScale.load(); }

        // The share that gives one pixel for each of the page's units, which the browser build drew
        // at before it used the screen's own pixels: never less than that.
        void SetSmallestScale(float scale);

        // Has the scene drawn at that share whatever happens; 0 lets it choose again.
        void SetFixedScale(float scale);

        // The time a frame may take where the settings ask for fewer than 60 a second.
        void SetFrameTime(double milliseconds) { _frameTime = milliseconds; }

        // Called by the commands of a frame that draws the scene.
        void OnSceneDrawn(float scale);

        // Once per refresh of the display, after the frame was run, if there was one.
        void OnRefresh(double now, bool hasFrame);

        // The page draws frames in its own time.
        void Pause();

        double GetChipTime() const { return _chipTime; }
    };
}

#endif
