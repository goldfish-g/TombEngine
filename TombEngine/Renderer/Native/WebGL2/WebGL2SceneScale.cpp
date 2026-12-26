#include "framework.h"
#include "Renderer/Native/WebGL2/WebGL2SceneScale.h"

#ifdef SDL_PLATFORM_EMSCRIPTEN

#include <emscripten.h>
#include <emscripten/html5.h>

namespace TEN::Renderer::Native::WebGL2
{
    constexpr auto SCALE_STEP			= 0.05f;	// To a larger size, of the screen's width and height.
    constexpr auto SCALE_DROP_MAX		= 0.8f;		// To a smaller one at once.
    constexpr auto LATE_SCALE_MAX		= 0.8f;		// For a scene the chip is late for at any size: hardly to be told from all of it.
    constexpr auto FIXED_SHARE			= 0.25;		// Of the chip's time for a scene of the screen's size, what doesn't
    constexpr auto FITTING_SHARE		= 0.87;		// go by its pixels. And the share of a frame's time it may fill.
    constexpr auto FRAMES_MAX			= 240;
    constexpr auto LATE_MAX				= 5;		// Of all of these, or of the recent ones, before the scene gets smaller.
    constexpr auto RECENT_FRAMES		= 30;
    constexpr auto RECENT_LATE_MAX		= 4;
    constexpr auto TRY_LATE_MAX			= 1;		// While a larger size is tried.
    constexpr auto SLOW_FRAMES			= 90;		// Or as many frames take longer than they should by the first share,
    constexpr auto SLOW_SHARE			= 1.1;		// or by the second while the chip needs longer than a frame has.
    constexpr auto SLIGHTLY_SLOW_SHARE	= 1.04;
    constexpr auto BEHIND_SHARE			= 1.06;
    constexpr auto GAIN_FRAMES			= 60;		// To tell whether a smaller size brought something: this share of the
    constexpr auto GAIN_SHARE			= 0.9;		// time a frame took, or this one of what it took too long, or
    constexpr auto GAIN_EXCESS_SHARE	= 0.5;		// frames in time.
    constexpr auto MUCH_SLOWER_FRAMES	= 15;		// A larger size that takes this much longer is given up at once.
    constexpr auto MUCH_SLOWER_SHARE	= 1.25;
    constexpr auto LATE_FRAME_COST		= 1000.0;	// Of the steady time.
    constexpr auto CHIP_ROOM_SHARE		= 0.9;		// Of a frame's time: a chip that needs less isn't what holds frames up.
    constexpr auto PAUSE				= 250.0;	// A longer time without a frame is loading, or a hidden page.
    constexpr auto SETTLE_TIME			= 400.0;	// After a pause.
    constexpr auto CHANGE_SETTLE_TIME	= 100.0;
    constexpr auto HELD_TIME			= 5000.0;
    constexpr auto TRY_TIME				= 5000.0;
    constexpr auto WAIT_FOR_LARGER		= 8000.0;	// Without a late frame.
    constexpr auto START_TIME			= 10000.0;	// A level's first seconds, with textures on their way and the chip still slow,
    constexpr auto START_LIMIT_TIME		= 15000.0;	// say little about the rest.
    constexpr auto FIRST_LIMIT_TIME		= 60000.0;
    constexpr auto MAX_LIMIT_TIME		= 960000.0;
    constexpr auto NO_GAIN_PAUSE		= 3000.0;
    constexpr auto NO_GAIN_PAUSE_GROWTH	= 4.0;
    constexpr auto MAX_NO_GAIN_PAUSE	= 960000.0;
    constexpr auto CHECK_PAUSE			= 60000.0;
    constexpr auto POLL_INTERVAL		= 2;
    constexpr auto CLOCK_OFFSET_DRIFT	= 0.01;		// A refresh.

    SceneScaleControl::SceneScaleControl()
    {
        ForgetTries();
    }

    void SceneScaleControl::ForgetTries()
    {
        _limit = 1.0f;
        _limitUntil = 0.0;
        _limitTime = FIRST_LIMIT_TIME;
        _noGainPause = NO_GAIN_PAUSE;
        _noSmallerBefore = 0.0;
        _noCheckBefore = 0.0;
        _checkPause = CHECK_PAUSE;
        _isTryingLarger = _isCheckingGain = _isCheckingLarger = false;
    }

    void SceneScaleControl::SetSmallestScale(float scale)
    {
        scale = std::clamp(scale, 0.1f, 1.0f);
        if (scale == _smallestScale.load())
            return;

        _smallestScale = scale;
        SetFirstScale(_chosenScale);
    }

    void SceneScaleControl::SetFirstScale(float scale)
    {
        _chosenScale = _heldScale = std::clamp(scale, _smallestScale.load(), 1.0f);
        if (_fixedScale == 0.0f)
            _scale = _chosenScale;
    }

    void SceneScaleControl::SetFixedScale(float scale)
    {
        _fixedScale = std::clamp(scale, 0.0f, 1.0f);
        _scale = (_fixedScale > 0.0f) ? _fixedScale : _chosenScale;
        Reset(emscripten_get_now(), SETTLE_TIME);
        _isTryingLarger = _isCheckingGain = _isCheckingLarger = false;
    }

    void SceneScaleControl::OnSceneDrawn(float scale)
    {
        _hasScene = true;

        // What was found out about the level before doesn't count for this one.
        if (_isLevelNew.exchange(false))
        {
            ForgetTries();
            _startedAt = emscripten_get_now();
        }

        if (_drawnScale != scale)
        {
            _drawnScale = scale;
            _changedAt = emscripten_get_now();
            Reset(_changedAt, CHANGE_SETTLE_TIME);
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
    void SceneScaleControl::WatchDisplay(double refreshTime)
    {
        if (_lastRefresh > 0.0)
            _refreshes.push_back(refreshTime - _lastRefresh);

        _lastRefresh = refreshTime;
        if (_refreshes.size() < 21)
            return;

        std::nth_element(_refreshes.begin(), _refreshes.begin() + 10, _refreshes.end());
        double time = _refreshes[10];
        _refreshes.clear();

        if (time < _displayTime || _lastChipTime < time * 0.6)
            _displayTime = time;
    }

    void SceneScaleControl::OnRefresh(double now, double refreshTime, bool hasFrame, double readyTime)
    {
        WatchDisplay(refreshTime);
        _clockOffset = std::min(now - refreshTime, _clockOffset + CLOCK_OFFSET_DRIFT);
        if (!hasFrame)
            return;

        bool hasScene = _hasScene;
        _hasScene = false;

        double interval = (_lastShown > 0.0) ? (refreshTime - _lastShown) : PAUSE;
        double lastShown = _lastShown;
        double lastRun = _lastRun;
        _lastShown = refreshTime;
        _lastRun = now;

        // Whether the chip was the one that held it up: it was still at work on the frame before for
        // most of the time that one had. Not where the engine had the frame ready after it was due: the chip
        // then takes its time as well. It hands one over once the one before was run, so that the time
        // since then is its own. While a script holds up the page, nobody asks for the fences.
        double frameTime = std::max(_frameTime, _displayTime);
        double chipTime = std::max(GetPendingChipTime(now), _lastChipTime);
        bool   isEngineLate = (readyTime > lastShown + frameTime + _clockOffset && readyTime - lastRun > frameTime * 0.5);
        bool   isPageLate = (_isPolling && now - _lastPoll > frameTime * 0.6);
        if (interval > frameTime * 1.5 && interval < PAUSE)
            (isEngineLate ? LateByEngine : (isPageLate ? LateByPage : LateByChip))++;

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
            // The page was hidden, or something took long: the device may have cooled down, or slowed down.
            if (interval >= PAUSE * 4)
            {
                ForgetTries();
                _startedAt = now;
            }

            Reset(now, SETTLE_TIME);
            return;
        }

        if (!hasScene || _fixedScale > 0.0f || now < _settledAt)
            return;

        auto frame = Frame{};
        frame.Interval = interval;
        frame.IsChipBusy = (chipTime > frameTime * 0.6 && !isEngineLate && !isPageLate);
        frame.IsLate = (interval > frameTime * 1.5 && frame.IsChipBusy);
        _frames.push_back(frame);
        if (_frames.size() > FRAMES_MAX)
            _frames.pop_front();

        _steadyTime = std::max(0.0, _steadyTime + (frame.IsLate ? -LATE_FRAME_COST : interval));
        Evaluate(now);
    }

    void SceneScaleControl::Evaluate(double now)
    {
        // A change on its way, with the frames the engine has recorded already.
        if (std::abs(_drawnScale - _scale.load()) > 0.01f)
            return;

        int count = (int)_frames.size();
        int recent = std::min(count, RECENT_FRAMES);
        int late = 0, recentLate = 0, busy = 0;
        double time = 0.0, recentTime = 0.0;
        for (int i = 0; i < count; i++)
        {
            bool isRecent = (i >= count - recent);
            busy += _frames[i].IsChipBusy ? 1 : 0;
            time += _frames[i].Interval;
            late += _frames[i].IsLate ? 1 : 0;
            recentLate += (_frames[i].IsLate && isRecent) ? 1 : 0;
            recentTime += isRecent ? _frames[i].Interval : 0.0;
        }

        double interval = (recent > 0) ? (recentTime / recent) : 0.0;
        double average = (count > 0) ? (time / count) : 0.0;
        double frameTime = std::max(_frameTime, _displayTime);

        if (_steadyTime >= HELD_TIME)
            _heldScale = _chosenScale;

        // A size a little larger: back at the first sign of trouble.
        if (_isTryingLarger)
        {
            if (late > TRY_LATE_MAX)
            {
                SetLimit(_scaleBefore, now);
                SetScale(_scaleBefore, now, "the larger one was too much");
                return;
            }

            if (now - _changedAt > TRY_TIME)
                _isTryingLarger = false;
        }

        // Whether frames come faster at a smaller size.
        auto isFaster = [&](double smallerTime, double largerTime)
        {
            return smallerTime <= largerTime * GAIN_SHARE || smallerTime <= frameTime * SLIGHTLY_SLOW_SHARE ||
                   largerTime - smallerTime >= (largerTime - frameTime) * GAIN_EXCESS_SHARE;
        };

        // The larger size again, as the scene stayed late at the smaller one.
        if (_isCheckingLarger)
        {
            bool isMuchSlower = (count >= MUCH_SLOWER_FRAMES && average > _intervalBefore * MUCH_SLOWER_SHARE);
            if (count < GAIN_FRAMES && !isMuchSlower)
                return;

            _isCheckingLarger = false;
            if (isFaster(_intervalBefore, average))
            {
                _noCheckBefore = now + _checkPause;
                _checkPause = std::min(_checkPause * 2.0, MAX_NO_GAIN_PAUSE);
                SetScale(_scaleBefore, now, "the smaller one is faster");
            }
            else
            {
                PauseSmaller(now);
            }

            return;
        }

        // Smaller sizes that brought nothing: the chip isn't what holds the frames up. A display shows a
        // frame at its next refresh only, so while the chip is behind, a gain may take one more step.
        auto hasGained = [&](double time)
        {
            // Or the chip was behind and isn't any more: whatever still holds frames up isn't the chip.
            return isFaster(time, _intervalToGain) ||
                   (_chipTimeToGain > frameTime * BEHIND_SHARE && _chipTime < frameTime * CHIP_ROOM_SHARE);
        };
        bool isSmallest = (_chosenScale <= _smallestScale.load());
        if (_isCheckingGain && count >= GAIN_FRAMES)
        {
            if (hasGained(average))
            {
                _isCheckingGain = false;
            }
            else if (_chipTime < frameTime * CHIP_ROOM_SHARE || isSmallest)
            {
                GiveUpGain(now);
                return;
            }
        }

        bool isSlow = (count >= SLOW_FRAMES && busy > count / 2 &&
                       (average > frameTime * SLOW_SHARE || (average > frameTime * SLIGHTLY_SLOW_SHARE && _chipTime > frameTime * BEHIND_SHARE)));
        if ((recentLate > RECENT_LATE_MAX || late > LATE_MAX || isSlow) && !isSmallest && now >= _noSmallerBefore)
        {
            if (!_isCheckingGain)
            {
                _isCheckingGain = true;
                _scaleToGain = _chosenScale;
                _intervalToGain = interval;
                _chipTimeToGain = _chipTime;
            }
            else if (_chosenScale < _scaleToGain * 0.7f && !hasGained(interval) && _chipTime > _chipTimeToGain * GAIN_SHARE)
            {
                // Half the pixels and as slow as ever.
                GiveUpGain(now);
                return;
            }

            float scale = GetFittingScale(std::max(interval, average), frameTime);
            SetLimit(scale, now);
            SetScale(scale, now, "frames came late");
            return;
        }

        // Late at a smaller size all the same. That it brought something may have been for another reason,
        // as the slow first seconds of a level were over by then.
        if (count >= FRAMES_MAX && busy > count / 2 && average > frameTime * SLOW_SHARE &&
            _chosenScale < LATE_SCALE_MAX - 0.01f && now >= _noCheckBefore)
        {
            _intervalBefore = average;
            _isCheckingGain = false;
            SetScale(LATE_SCALE_MAX, now, "late at the smaller one too");
            _isCheckingLarger = true;
            return;
        }

        if (_chosenScale < 1.0f && _steadyTime >= WAIT_FOR_LARGER)
        {
            float scale = std::min(_chosenScale + SCALE_STEP, 1.0f);
            if (scale <= _limit || now >= _limitUntil)
            {
                _isCheckingGain = false;
                SetScale(scale, now, "no late frames");
                _isTryingLarger = true;
            }
        }
    }

    // The size the chip draws in the time a frame has, with a little to spare, going by the time it
    // takes for the one now.
    float SceneScaleControl::GetFittingScale(double chipTime, double frameTime) const
    {
        double share  = FIXED_SHARE + (1.0 - FIXED_SHARE) * _chosenScale * _chosenScale;
        double pixels = (share * FITTING_SHARE * frameTime / chipTime - FIXED_SHARE) / (1.0 - FIXED_SHARE);
        float  scale  = std::sqrt((float)std::max(pixels, 0.0));
        return std::max(std::clamp(scale, _chosenScale * SCALE_DROP_MAX, _chosenScale - SCALE_STEP), _smallestScale.load());
    }

    void SceneScaleControl::SetLimit(float scale, double now)
    {
        bool isStart = (now - _startedAt < START_TIME);
        _limit = scale;
        _limitUntil = now + (isStart ? START_LIMIT_TIME : _limitTime);
        if (!isStart)
            _limitTime = std::min(_limitTime * 2.0, MAX_LIMIT_TIME);
    }

    void SceneScaleControl::PauseSmaller(double now)
    {
        // Tried again soon at first: in a level's first seconds a phone took as long at any size, for shaders
        // used for the first time, and as the browser asked for every second frame only.
        _noSmallerBefore = now + _noGainPause;
        _noGainPause = std::min(_noGainPause * NO_GAIN_PAUSE_GROWTH, MAX_NO_GAIN_PAUSE);
    }

    void SceneScaleControl::GiveUpGain(double now)
    {
        PauseSmaller(now);
        _isCheckingGain = false;
        _limitUntil = 0.0;

        // Not all of the screen's size: the chip is late there too, and a phone gets warm from it, and slower.
        float scale = std::max(std::min(_scaleToGain, LATE_SCALE_MAX), _smallestScale.load());
        if (scale != _chosenScale)
            SetScale(scale, now, "the smaller one brought nothing");
    }

    void SceneScaleControl::SetScale(float scale, double now, const char* reason)
    {
        int	   count = std::min((int)_frames.size(), RECENT_FRAMES);
        double time = 0.0;
        for (int i = (int)_frames.size() - count; i < (int)_frames.size(); i++)
            time += _frames[i].Interval;

        TENLog(fmt::format("3D scene drawn at {:.0f} % of the screen's size, before at {:.0f} %: {} ({:.1f} ms a frame, the graphics chip {:.1f} ms).",
            scale * 100.0f, _chosenScale * 100.0f, reason, time / std::max(count, 1), _chipTime), LogLevel::Info);

        _scaleBefore = _chosenScale;
        _chosenScale = scale;
        _scale = scale;
        _changedAt = now;
        _isTryingLarger = _isCheckingLarger = false;
        ChangeCount++;
        Reset(now, CHANGE_SETTLE_TIME);
    }
}

#endif
