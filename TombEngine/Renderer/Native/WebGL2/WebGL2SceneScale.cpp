#include "framework.h"
#include "Renderer/Native/WebGL2/WebGL2SceneScale.h"

#ifdef SDL_PLATFORM_EMSCRIPTEN

#include <emscripten.h>
#include <emscripten/html5.h>

namespace TEN::Renderer::Native::WebGL2
{
    constexpr auto SCALE_STEP			 = 0.85f;	// Between one size and the next: about seven tenths of the pixels.
    constexpr auto FRAMES_MAX			 = 120;
    constexpr auto RECENT_FRAMES		 = 30;
    constexpr auto RECENT_LATE_MAX		 = 4;		// Of the recent frames, before the scene gets smaller.
    constexpr auto TRY_LATE_MAX			 = 3;		// Of the recent frames while a larger size is tried.
    constexpr auto SLOW_FRAMES			 = 90;		// Or as many frames take longer than they should by the first share,
    constexpr auto SLOW_SHARE			 = 1.1;		// or by the second while the chip needs longer than a frame has.
    constexpr auto SLIGHTLY_SLOW_SHARE	 = 1.04;
    constexpr auto BEHIND_SHARE			 = 1.06;
    constexpr auto GAIN_FRAMES			 = 60;		// To tell whether a smaller size brought something: this share of the
    constexpr auto GAIN_SHARE			 = 0.9;		// time a frame took, or frames in time.
    constexpr auto LATE_FRAME_COST		 = 250.0;	// Of the steady time, so that one frame in 15 stops its growth.
    constexpr auto PAUSE				 = 250.0;	// A longer time without a frame is loading, or a hidden page.
    constexpr auto SETTLE_TIME			 = 400.0;	// After a change or a pause.
    constexpr auto TRY_TIME				 = 4000.0;
    constexpr auto FIRST_WAIT_FOR_LARGER = 8000.0;
    constexpr auto MAX_WAIT_FOR_LARGER	 = 240000.0;
    constexpr auto HELD_TIME			 = 120000.0; // A larger size given up before was too much from the start.
    constexpr auto NO_GAIN_PAUSE		 = 60000.0;
    constexpr auto MAX_NO_GAIN_PAUSE	 = 960000.0;
    constexpr auto POLL_INTERVAL		 = 2;

    SceneScaleControl::SceneScaleControl()
    {
        ForgetTries();
    }

    void SceneScaleControl::ForgetTries()
    {
        _waitForLarger = FIRST_WAIT_FOR_LARGER;
        _noGainPause = NO_GAIN_PAUSE;
        _noSmallerBefore = 0.0;
    }

    void SceneScaleControl::SetSmallestScale(float scale)
    {
        scale = std::clamp(scale, 0.1f, 1.0f);
        if (scale == _smallestScale.load())
            return;

        _smallestScale = scale;

        _scales = { 1.0f };
        for (float next = SCALE_STEP; next > scale * 1.05f; next *= SCALE_STEP)
            _scales.push_back(next);

        if (scale < 1.0f)
            _scales.push_back(scale);

        _index = std::min(_index, (int)_scales.size() - 1);
        if (_fixedScale == 0.0f)
            _scale = _scales[_index];
    }

    void SceneScaleControl::SetFixedScale(float scale)
    {
        _fixedScale = std::clamp(scale, 0.0f, 1.0f);
        _scale = (_fixedScale > 0.0f) ? _fixedScale : _scales[_index];
        Reset(emscripten_get_now(), SETTLE_TIME);
        _isTryingLarger = _isCheckingGain = false;
    }

    void SceneScaleControl::OnSceneDrawn(float scale)
    {
        _hasScene = true;

        if (_drawnScale != scale)
        {
            _drawnScale = scale;
            _changedAt = emscripten_get_now();
            Reset(_changedAt, SETTLE_TIME);
        }
    }

    void SceneScaleControl::Reset(double now, double settleTime)
    {
        _frames.clear();
        _steadyTime = 0.0;
        _settledAt = now + settleTime;
        _chipTime = 0.0;
    }

    void SceneScaleControl::Pause()
    {
        for (auto& fence : _fences)
            glDeleteSync(fence.Sync);

        _fences.clear();
        _lastShown = 0.0;
        _lastRefresh = 0.0;
        _hasScene = false;
        Reset(emscripten_get_now(), SETTLE_TIME);
    }

    // The chip's time for the oldest frame it hasn't finished, so far.
    double SceneScaleControl::GetPendingChipTime(double now) const
    {
        return _fences.empty() ? 0.0 : (now - std::max(_fences.front().Submitted, _lastFinished));
    }

    void SceneScaleControl::PollFences()
    {
        double now = emscripten_get_now();
        _lastPoll = now;
        if (emscripten_is_webgl_context_lost(emscripten_webgl_get_current_context()))
            _fences.clear();

        while (!_fences.empty())
        {
            GLint status = GL_UNSIGNALED;
            GLsizei length = 0;
            glGetSynciv(_fences.front().Sync, GL_SYNC_STATUS, 1, &length, &status);
            if (status != GL_SIGNALED)
                break;

            _lastChipTime = GetPendingChipTime(now);
            _chipTime = (_chipTime == 0.0) ? _lastChipTime : (_chipTime * 0.9 + _lastChipTime * 0.1);
            _lastFinished = now;

            glDeleteSync(_fences.front().Sync);
            _fences.pop_front();
        }

        _isPolling = !_fences.empty();
        if (_isPolling)
            emscripten_async_call([](void* control) { ((SceneScaleControl*)control)->PollFences(); }, this, POLL_INTERVAL);
    }

    // A display may refresh less than 60 times a second, as a phone's does when it saves power. That
    // shows while the chip isn't busy: a browser also asks for fewer frames when it is behind.
    void SceneScaleControl::WatchDisplay(double now)
    {
        if (_lastRefresh > 0.0)
            _refreshes.push_back(now - _lastRefresh);

        _lastRefresh = now;
        if (_refreshes.size() < 21)
            return;

        std::nth_element(_refreshes.begin(), _refreshes.begin() + 10, _refreshes.end());
        double time = _refreshes[10];
        _refreshes.clear();

        if (time < _displayTime || _lastChipTime < time * 0.6)
            _displayTime = time;
    }

    void SceneScaleControl::OnRefresh(double now, bool hasFrame)
    {
        WatchDisplay(now);
        if (!hasFrame)
            return;

        bool hasScene = _hasScene;
        _hasScene = false;

        double interval = (_lastShown > 0.0) ? (now - _lastShown) : PAUSE;
        _lastShown = now;

        // Whether the chip was the one that held it up: it was still at work on the frame before for
        // most of the time that one had. While a script holds up the page, nobody asks for the fences.
        double frameTime = std::max(_frameTime, _displayTime);
        double chipTime = std::max(GetPendingChipTime(now), _lastChipTime);
        bool   wasHeldUp = (_isPolling && now - _lastPoll > frameTime * 0.6);

        // The fence tells when the chip is done with this frame.
        if (_fixedScale == 0.0f && _smallestScale.load() < 1.0f && _fences.size() < 4)
        {
            _fences.push_back(Fence{ glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0), emscripten_get_now() });
            glFlush();
            if (!_isPolling)
            {
                _isPolling = true;
                _lastPoll = emscripten_get_now();
                emscripten_async_call([](void* control) { ((SceneScaleControl*)control)->PollFences(); }, this, POLL_INTERVAL);
            }
        }

        if (interval >= PAUSE)
        {
            // Another level may need less: what was found out about other sizes no longer counts.
            if (interval >= PAUSE * 4)
                ForgetTries();

            Reset(now, SETTLE_TIME);
            return;
        }

        if (!hasScene || _fixedScale > 0.0f || now < _settledAt)
            return;

        auto frame = Frame{};
        frame.Interval = interval;
        frame.IsChipBusy = (chipTime > frameTime * 0.6 && !wasHeldUp);
        frame.IsLate = (interval > frameTime * 1.5 && frame.IsChipBusy);
        _frames.push_back(frame);
        if (_frames.size() > FRAMES_MAX)
            _frames.pop_front();

        _steadyTime = std::max(0.0, _steadyTime + (frame.IsLate ? -LATE_FRAME_COST : interval));
        Evaluate(now);
    }

    void SceneScaleControl::Evaluate(double now)
    {
        // A change on its way: the engine creates what it draws to over a few frames.
        if (std::abs(_drawnScale - _scale.load()) > 0.01f)
            return;

        int count = (int)_frames.size();
        int recent = std::min(count, RECENT_FRAMES);
        int recentLate = 0, busy = 0;
        double time = 0.0, recentTime = 0.0;
        for (int i = 0; i < count; i++)
        {
            bool isRecent = (i >= count - recent);
            busy += _frames[i].IsChipBusy ? 1 : 0;
            time += _frames[i].Interval;
            recentLate += (_frames[i].IsLate && isRecent) ? 1 : 0;
            recentTime += isRecent ? _frames[i].Interval : 0.0;
        }

        double interval = (recent > 0) ? (recentTime / recent) : 0.0;
        double average = (count > 0) ? (time / count) : 0.0;
        double frameTime = std::max(_frameTime, _displayTime);

        // A larger size: back at the first sign of trouble, and the next try later.
        if (_isTryingLarger)
        {
            if (recentLate > TRY_LATE_MAX)
            {
                _isTryingLarger = false;
                _waitForLarger = std::min(_waitForLarger * 2.0, MAX_WAIT_FOR_LARGER);
                SetIndex(_indexBefore, now, "the larger one was too much");
                return;
            }

            if (now - _changedAt > TRY_TIME)
                _isTryingLarger = false;
        }

        // Smaller sizes that brought nothing: the chip isn't what holds the frames up. A display shows a
        // frame at its next refresh only, so while the chip is behind, a gain may take one more step.
        if (_isCheckingGain && count >= GAIN_FRAMES)
        {
            if (average <= _intervalToGain * GAIN_SHARE || average <= frameTime * SLIGHTLY_SLOW_SHARE)
            {
                _isCheckingGain = false;
            }
            else if (_chipTime < frameTime * 0.9 || _index + 1 == (int)_scales.size())
            {
                _isCheckingGain = false;
                _noSmallerBefore = now + _noGainPause;
                _noGainPause = std::min(_noGainPause * 2.0, MAX_NO_GAIN_PAUSE);
                SetIndex(_indexToGain, now, "the smaller one brought nothing");
                return;
            }
        }

        bool isSlow = (count >= SLOW_FRAMES && busy > count / 2 &&
                       (average > frameTime * SLOW_SHARE || (average > frameTime * SLIGHTLY_SLOW_SHARE && _chipTime > frameTime * BEHIND_SHARE)));
        bool isTooSlow = (count >= 10 && recentLate > RECENT_LATE_MAX) || isSlow;
        if (isTooSlow && _index + 1 < (int)_scales.size() && now >= _noSmallerBefore)
        {
            // As many pixels as the chip draws in the time a frame has, going by the time it takes
            // now, with a little to spare. Not all of its work is pixels, so it may take another step.
            float share = std::sqrt((float)std::clamp(frameTime * 0.92 / std::max(interval, 1.0), 0.05, 1.0)) * _scales[_index];
            int index = _index + 1;
            while (index + 1 < (int)_scales.size() && _scales[index] > share * 1.03f)
                index++;

            // The larger size held for a moment only: that one is too much all the same.
            if (now - _changedAt < HELD_TIME && _indexBefore > _index)
                _waitForLarger = std::min(_waitForLarger * 2.0, MAX_WAIT_FOR_LARGER);

            if (!_isCheckingGain)
            {
                _isCheckingGain = true;
                _indexToGain = _index;
                _intervalToGain = interval;
            }

            _isTryingLarger = false;
            SetIndex(index, now, "frames came late");
            return;
        }

        if (_index > 0 && _steadyTime >= _waitForLarger)
        {
            _isTryingLarger = true;
            _isCheckingGain = false;
            SetIndex(_index - 1, now, "there is time to spare");
        }
    }

    void SceneScaleControl::SetIndex(int index, double now, const char* reason)
    {
        double frameCount = std::max(1.0, (double)std::min((int)_frames.size(), RECENT_FRAMES));
        double time = 0.0;
        for (int i = std::max(0, (int)_frames.size() - RECENT_FRAMES); i < (int)_frames.size(); i++)
            time += _frames[i].Interval;

        TENLog(fmt::format("3D scene drawn at {:.0f} % of the screen's size, before at {:.0f} %: {} ({:.1f} ms a frame, the graphics chip {:.1f} ms).",
            _scales[index] * 100.0f, _scales[_index] * 100.0f, reason, time / frameCount, _chipTime), LogLevel::Info);

        _indexBefore = _index;
        _index = index;
        _scale = _scales[index];
        _changedAt = now;
        ChangeCount++;
        Reset(now, SETTLE_TIME);
    }
}

#endif
