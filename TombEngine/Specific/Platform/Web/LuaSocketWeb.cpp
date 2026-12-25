#include "framework.h"
#include "Specific/Platform/Web/LuaSocketWeb.h"

#ifdef SDL_PLATFORM_EMSCRIPTEN

#include <chrono>

namespace TEN::Platform
{
    // Names, return values and error texts are LuaSocket 3's. Gets the clock and the function
    // that writes to the log, and returns the function that looks up a module by name.
    static constexpr auto STAND_IN_SCRIPT = R"lua(
local getTime, log = ...

local UNREACHABLE    = "Network is unreachable"
local HOST_NOT_FOUND = "host not found"

local function succeed() return 1 end
local function doNothing() end
local function failToReach() return nil, UNREACHABLE end
local function failToFindHost() return nil, HOST_NOT_FOUND end
local function failWithTimeout() return nil, "timeout" end

local function makeClass(methods)
    methods.close       = succeed
    methods.settimeout  = succeed
    methods.setoption   = succeed
    methods.getoption   = function() return nil, "unsupported option" end
    methods.getfd       = function() return -1 end
    methods.setfd       = doNothing
    methods.dirty       = function() return false end
    methods.getfamily   = function() return "inet" end
    methods.getsockname = function() return "0.0.0.0", 0, "inet" end
    methods.getpeername = function() return nil, "Socket is not connected" end

    local class = { __index = methods }
    return function() return setmetatable({}, class) end
end

local tcp = makeClass(
{
    connect  = failToReach,
    bind     = succeed,
    listen   = succeed,
    accept   = failWithTimeout,
    send     = function() return nil, "closed", 0 end,
    receive  = function(_, _, prefix) return nil, "closed", prefix or "" end,
    shutdown = succeed,
    getstats = function() return 0, 0, 0 end,
    setstats = succeed
})

local udp = makeClass(
{
    setsockname = succeed,
    setpeername = failToReach,
    send        = failToReach,
    sendto      = failToReach,
    receive     = failWithTimeout,
    receivefrom = failWithTimeout
})

-- Errors thrown by what newtry() makes, which protect() turns into return values.
local exceptionClass = {}

local function newTry(finalizer)
    return function(...)
        if ... then
            return ...
        end

        if finalizer then
            pcall(finalizer)
        end

        error(setmetatable({ (select(2, ...)) }, exceptionClass), 0)
    end
end

local function returnOrThrow(isSuccess, ...)
    if isSuccess then
        return ...
    end

    local err = ...
    if getmetatable(err) == exceptionClass then
        return nil, err[1]
    end

    error(err, 0)
end

local function protect(func)
    return function(...) return returnOrThrow(pcall(func, ...)) end
end

local modules = {}

modules["socket.core"] = function()
    return
    {
        _VERSION        = "LuaSocket 3.0",
        _DEBUG          = false,
        _SETSIZE        = 64,
        _SOCKETINVALID  = -1,
        _DATAGRAMSIZE   = 8192,

        tcp = tcp, tcp4 = tcp, tcp6 = tcp,
        udp = udp, udp4 = udp, udp6 = udp,

        connect = failToReach,
        select  = function() return {}, {}, "timeout" end,

        dns =
        {
            gethostname = function() return "localhost" end,
            toip        = failToFindHost,
            tohostname  = failToFindHost,
            getaddrinfo = failToFindHost,
            getnameinfo = failToFindHost
        },

        gettime  = getTime,
        sleep    = doNothing,
        skip     = function(count, ...) return select(count + 1, ...) end,
        newtry   = newTry,
        protect  = protect,
        __unload = doNothing
    }
end

-- LuaSocket's other DLL, which prepares text for being sent. There is nothing to send.
modules["mime.core"] = function()
    return
    {
        _VERSION = "MIME 1.0.3",

        b64 = doNothing, unb64 = doNothing, qp  = doNothing, unqp = doNothing, qpwrp = doNothing,
        wrp = doNothing, eol   = doNothing, dot = doNothing
    }
end

return function(name)
    local module = modules[name]
    if not module then
        return nil
    end

    log(name)
    return module
end
)lua";

    static int GetTime(lua_State* luaStatePtr)
    {
        auto time = std::chrono::system_clock::now().time_since_epoch();
        lua_pushnumber(luaStatePtr, std::chrono::duration<double>(time).count());
        return 1;
    }

    static int LogUse(lua_State* luaStatePtr)
    {
        TENLog("The game asks for the network library '" + std::string(luaL_checkstring(luaStatePtr, 1)) +
            "'. There is no network for it in the browser, so it plays as if not connected.", LogLevel::Info);
        return 0;
    }

    void AddLuaSocketStandIn(lua_State* luaStatePtr)
    {
        int top = lua_gettop(luaStatePtr);

        if (luaL_loadbuffer(luaStatePtr, STAND_IN_SCRIPT, strlen(STAND_IN_SCRIPT), "=LuaSocketWeb") == LUA_OK)
        {
            lua_pushcfunction(luaStatePtr, GetTime);
            lua_pushcfunction(luaStatePtr, LogUse);

            if (lua_pcall(luaStatePtr, 2, 1, 0) == LUA_OK)
            {
                // Last among the functions that look for modules, after those that look for files.
                lua_getglobal(luaStatePtr, "package");
                lua_getfield(luaStatePtr, -1, "searchers");
                lua_pushvalue(luaStatePtr, top + 1);
                lua_rawseti(luaStatePtr, -2, (lua_Integer)lua_rawlen(luaStatePtr, -2) + 1);
                lua_settop(luaStatePtr, top);
                return;
            }
        }

        TENLog("The network library's stand-in failed: " + std::string(lua_tostring(luaStatePtr, -1)), LogLevel::Error);
        lua_settop(luaStatePtr, top);
    }
}

#endif
