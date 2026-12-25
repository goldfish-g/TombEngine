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
    constexpr auto LATE_MAX				 = 8;		// Of all kept.
    constexpr auto TRY_LATE_MAX			 = 2;		// Of the recent frames while a larger size is tried.
    constexpr auto PAUSE				 = 250.0;	// A longer time without a frame is loading, or a hidden page.
    constexpr auto SETTLE_TIME			 = 400.0;	// After a change or a pause.
    constexpr auto TRY_TIME				 = 4000.0;
    constexpr auto FIRST_WAIT_FOR_LARGER = 6000.0;
    constexpr auto MAX_WAIT_FOR_LARGER	 = 120000.0;
    constexpr auto NO_GAIN_PAUSE		 = 60000.0;
    constexpr auto POLL_INTERVAL		 = 2;

    SceneScaleControl::SceneScaleControl()
    {
        _waitForLarger = FIRST_WAIT_FOR_LARGER;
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

    void SceneScaleControl::OnRefresh(double now, bool hasFrame)
    {
        // How often the display asks for a frame, when nothing holds it up: the shortest of the
        // middle times of a few refreshes. A frame is due at each, but sixty a second will do.
        if (_lastRefresh > 0.0)
        {
            _refreshes.push_back(now - _lastRefresh);
            if (_refreshes.size() >= 21)
            {
                std::nth_element(_refreshes.begin(), _refreshes.begin() + 10, _refreshes.end());
                _shortestRefresh = std::min(_shortestRefresh, _refreshes[10]);
                _refreshes.clear();
            }
        }
        _lastRefresh = now;

        if (!hasFrame)
            return;

        bool hasScene = _hasScene;
        _hasScene = false;

        double interval = (_lastShown > 0.0) ? (now - _lastShown) : PAUSE;
        _lastShown = now;

        // Whether the chip was the one that held it up: it was still at work on the frame before for
        // most of the time that one had. A slow script or loading leaves it idle meanwhile.
        double frameTime = std::max(_frameTime, (_shortestRefresh < 1000.0) ? _shortestRefresh : 0.0);
        double chipTime = std::max(GetPendingChipTime(now), _lastChipTime);

        // The fence tells when the chip is done with this frame.
        if (_fixedScale == 0.0f && _smallestScale.load() < 1.0f && _fences.size() < 4)
        {
            _fences.push_back(Fence{ glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0), emscripten_get_now() });
            glFlush();
            if (!_isPolling)
            {
                _isPolling = true;
                emscripten_async_call([](void* control) { ((SceneScaleControl*)control)->PollFences(); }, this, POLL_INTERVAL);
            }
        }

        if (interval >= PAUSE)
        {
            // Another level may need less: what was found out about larger sizes no longer counts.
            if (interval >= PAUSE * 4)
            {
                _waitForLarger = FIRST_WAIT_FOR_LARGER;
                _noSmallerBefore = 0.0;
            }

            Reset(now, SETTLE_TIME);
            return;
        }

        if (!hasScene || _fixedScale > 0.0f || now < _settledAt)
            return;

        auto frame = Frame{};
        frame.Interval = interval;
        frame.IsLate = (interval > frameTime * 1.5 && chipTime > frameTime * 0.6);
        _frames.push_back(frame);
        if (_frames.size() > FRAMES_MAX)
            _frames.pop_front();

        _steadyTime = frame.IsLate ? 0.0 : (_steadyTime + interval);
        Evaluate(now);
    }

    void SceneScaleControl::Evaluate(double now)
    {
        // A change on its way: the engine creates what it draws to over a few frames.
        if (std::abs(_drawnScale - _scale.load()) > 0.01f)
            return;

        int count = (int)_frames.size();
        int recent = std::min(count, RECENT_FRAMES);
        int late = 0, recentLate = 0;
        double recentTime = 0.0;
        for (int i = 0; i < count; i++)
        {
            bool isRecent = (i >= count - recent);
            late += _frames[i].IsLate ? 1 : 0;
            recentLate += (_frames[i].IsLate && isRecent) ? 1 : 0;
            recentTime += isRecent ? _frames[i].Interval : 0.0;
        }

        double interval = (recent > 0) ? (recentTime / recent) : 0.0;
        double frameTime = std::max(_frameTime, (_shortestRefresh < 1000.0) ? _shortestRefresh : 0.0);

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

        // A smaller size that brought nothing: the chip isn't what holds the frames up.
        if (_isCheckingGain && count >= RECENT_FRAMES)
        {
            _isCheckingGain = false;
            if (interval > _intervalBefore * 0.95 && (_chipTimeBefore <= 0.0 || _chipTime > _chipTimeBefore * 0.95) && interval > frameTime * 1.25)
            {
                _noSmallerBefore = now + NO_GAIN_PAUSE;
                SetIndex(_indexBefore, now, "the smaller one brought nothing");
                return;
            }
        }

        bool isTooSlow = (count >= 10 && (recentLate > RECENT_LATE_MAX || late > LATE_MAX));
        if (isTooSlow && _index + 1 < (int)_scales.size() && now >= _noSmallerBefore)
        {
            // As many pixels as the chip draws in the time a frame has, going by the time it takes
            // now, with a little to spare. Not all of its work is pixels, so it may take another step.
            float share = std::sqrt((float)std::clamp(frameTime * 0.92 / std::max(interval, 1.0), 0.05, 1.0)) * _scales[_index];
            int index = _index + 1;
            while (index + 1 < (int)_scales.size() && _scales[index] > share * 1.03f)
                index++;

            // Soon after a larger size held for a moment: that one is too much all the same.
            if (now - _changedAt < _waitForLarger && index == _indexBefore)
                _waitForLarger = std::min(_waitForLarger * 2.0, MAX_WAIT_FOR_LARGER);

            _intervalBefore = interval;
            _chipTimeBefore = _chipTime;
            _isCheckingGain = true;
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
