#pragma once

#ifdef SDL_PLATFORM_EMSCRIPTEN

struct lua_State;

namespace TEN::Platform
{
    // Games with online play ship LuaSocket, a Lua library. Its Lua files are among the
    // game's scripts, but the part that talks to the network ("socket.core") is a Windows
    // DLL, and a script that asks for it stops the level. The browser has no such part and
    // gives a page no plain network connections either, so this gives those scripts a
    // stand-in that behaves as LuaSocket does on a PC without a network: sockets can be
    // made, but connecting fails and nothing arrives. A game that can be played without its
    // server then starts for one player.
    //
    // It is only used when a script asks for the part and the game has no such script itself.
    void AddLuaSocketStandIn(lua_State* luaStatePtr);
}

#endif
