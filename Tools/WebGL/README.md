# TombEngine in the browser

The browser build of TombEngine: WebAssembly with Emscripten, drawing with WebGL 2.
It builds from the same sources as the Windows build; what only exists on Windows
has a browser counterpart.

## Building

Everything builds in the image of this folder's `Dockerfile` (Emscripten, SDL 3,
Lua, LZ4, DirectXMath and the shader tools, at the versions TombEngine uses):

    docker build -t ten-webgl-dev Tools/WebGL
    docker run --rm -v <repo>:/ten -w /ten ten-webgl-dev Tools/WebGL/build.sh /ten/build-web

`build.sh` configures `CMakeLists.txt` and builds `TombEngine.js`, `TombEngine.wasm`
and `TombEngine.data` (the engine's own shaders, compiled for WebGL, and the dummy
title level). The sources are read from `TombEngine.vcxproj`.
It puts `LICENSE` and `LIBRARIES.txt` beside them, the notices of the libraries in the
engine, which several of their licences want to go along with every copy.

## How it maps to the Windows build

- **Renderer** - `Renderer/Native/WebGL2` implements the graphics device interface
  the Direct3D 11 renderer implements. WebGL can only be used from the page's main
  thread while the engine draws from its own threads, so the device records every
  call and the main thread plays each presented frame back once per display
  refresh. It keeps Direct3D 11's state and rules (what an empty slot reads, what
  ClearState resets, render targets that can't be read while drawn to).
- **Shaders** - `compile_shaders.py` compiles a game's HLSL shaders ahead of time
  (DXC, SPIRV-Cross) into GLSL ES 3.00, as the Windows build compiles them at
  start-up. It writes `Shaders/WebGL.tenshaders` for a game; games without one
  use the engine's. A few Direct3D features GLSL ES lacks are rewritten on the
  way: structured buffers, comparison sampling of float textures, effect-file
  samplers, Direct3D constant buffer packing.
- **Textures** - `WebGL2TextureLoader.cpp` reads DDS files and pictures as DirectXTK
  does on Windows, and decodes block formats the browser can't sample. Phones
  sample neither the PNG pictures most levels hold nor their DXT5 blocks, and as
  pixels a level's textures fill hundreds of megabytes there, so where the browser
  takes ETC2 but not S3TC the loader compresses them to ETC2/EAC (etcpak) as they
  load, mipmaps included. Desktops keep them as the Windows build does.
- **Constant buffer size** - Direct3D 11 takes constant buffers of 64 KB, WebGL 2
  devices as little as 16 KB (iPhones and most Macs). On those, the arrays the
  largest buffers end with (objects, sprites) are declared shorter when the
  shaders load, and the renderer draws instanced statics and sprites in batches
  that fit (`IGraphicsDevice::GetMaxConstantBufferSize()`).
- **Platform** - `Specific/Platform/Web` holds the platform subsystem, a log that
  can't deadlock the page, and what replaces the libraries with no browser build: a
  mixer for BASS (sound), the browser's own `<video>` for libVLC (`VideoWeb.cpp`), and
  nothing for Discord (nothing to talk to in a page).
- **Games with online play** - ask for LuaSocket, whose network part is a Windows DLL.
  `LuaSocketWeb.cpp` answers in its place as it does on a PC without a network, so such
  a game starts for one player if its scripts allow playing without their server.
- **Keys scripts ask for** - many games read the arrow keys, Ctrl or Space themselves, for menus of
  their own, and some move Lara by W, A, S and D. A touch button or the gamepad stands in for the
  key its action has on the keyboard, and the stick for the four letters while a script asks for
  them all (`GetRawKeyStandIn` in `Input.cpp`).
- **Text entry on touchscreens** - scripts let the player type by asking for every letter
  key, which the touch controls do not have. While one does, `pre.js` shows a text field over
  the game (`#tenWebTextEntry`), which brings up the device's keyboard, and what is typed
  there reaches the script as key presses (`TextEntryWeb.cpp`). A page that goes fullscreen has
  to do so with an element that holds the canvas and the field, not the canvas alone.
- **Videos** - play in `<video>` elements of the page (`Module.tenWebVideo` in
  `pre.js`): the browser decodes them and plays their sound, and the engine copies
  each frame into its video texture on the GPU, scaled down to 2048 pixels at most.
  The page can tell the engine where a video is with `Module.tenWebVideoUrl(path)`,
  so videos stream instead of loading into memory. Browsers play H.264 or VP9 video
  in MP4 or WebM; Chrome also plays Matroska (`.mkv`), other browsers don't. The
  converter of the super repo (`ten-convert`) makes every video H.264 in MP4, named
  `.mp4`, and a video a script names `Intro.mkv` is found as `Intro.mp4`.
- **Resolution** - the picture has the screen's own pixels, one to one, which a phone has two
  to three times as many of as the page's units say, each way. `Module.tenWebGetCanvasSize`
  in `pre.js` tells the engine the canvas's size in them on every refresh, so it follows the
  device being turned, fullscreen and the browser's zoom, and the width and height in a
  player's settings don't matter. A page only has to size the canvas with CSS; its `width` and
  `height` belong to the engine.
- **3D scene's resolution** - where the graphics chip can't keep up with the display, the scene
  is drawn with fewer pixels and scaled up, while texts, menus, bars and all else in 2D keep the
  screen's (`WebGL2SceneScale.h` decides, `Renderer::SetDrawSize` applies it). A smaller scene uses a
  part of the surfaces, which are created once: creating others makes a browser skip frames.
  Shaders that read them mean that part by 0 to 1, which `LimitToUsedPart` in
  `WebGL2ShaderLibrary.cpp` sees to as it loads them; the log names one that it missed.
  The scene never has fewer than one pixel for each of the page's units. Where that is all the screen
  has, as on most desktops, nothing changes. `Tools/WebGL/scene-scale-sim` plays the decisions
  against a simulated display and chip. Ambient occlusion has half the scene's width and
  height, down to the same limit.
- **Constants** - what the draws of a frame are given goes to the graphics chip in one upload,
  and each draw is bound to its part (`Executor::BeginList`). Structured buffers are textures here,
  one for each content (`WebGL2StructuredBuffer`), so that none is written to between draws.
- **Shaders** - each pair starts compiling as the engine starts, so that no frame waits for it
  (`WebGL2GraphicsDevice::CreateShader`, which lists the pairs whose stages are loaded one by one).
  The log names those a frame waited for.
- **Lost graphics** - then nothing the engine made for the chip is left, and it draws no more.
  The page gets `webglcontextlost` on the canvas and has to start the engine anew, as
  `ten-web/play.html` in the super repo does from the newest save.
- **Measuring** - `TENWebGetFrameCount` and `TENWebGetFrameStat` tell a page where frames take
  their time. With `TENWebHoldFrames` and `TENWebDrawFrame` the page draws the frames itself, to
  see how many the device could draw beyond the display's rate, `Module.tenWebRenderScale` has
  the engine draw at that many times the size, and `TENWebSetGraphicsOption` changes ambient
  occlusion, antialiasing and the 3D scene's resolution for the run. `Module.tenWebSceneScale`
  fixes the latter from the start, in percent, and `Module.tenWebFirstSceneScale` is only what
  the engine begins with: a page can keep what `TENWebGetFrameStat(24)` says the game held.
  `ten-web/meter.js` in the super repo uses them.
- **Levels of older versions** - the converter of the super repo brings them to 2.0 and says in the
  last number of the level's version, which Tomb Editor leaves at 0, which TombEngine 1.x it was
  made for: 92 for 1.9.2, 101 for 1.10.1 (`g_Level.MadeFor`, `MadeFor` in the shaders). Light,
  shadows, fog and water are then as that version drew them, see the uses of `MADE_FOR_`. What
  one light does to one pixel is worked out in `BindLight` or in one formula for all versions as far
  as possible: comparing versions there costs every level time. Any other level is drawn as on
  Windows.
- **Memory** - a browser refuses more memory where Windows would use its page file, and what asked
  for it fails in its own way. The engine notes refusals (`WebMemory.h`): a level that can't be loaded
  after one says so with `Module.onEngineError`, and `TENWebWasMemoryRefused()` tells the page
  whether one came before the engine stopped.
- **Threads** - a browser ends them when the player leaves the page. Safari before 27.3 cannot end one
  that sleeps without a time limit, so none sleeps for more than a second at once (`WebThreads.cpp`).
- **Main loop** - `Specific/EngineMain.cpp` runs the window's events and the frames
  from the page's loop instead of its own.
- **Files** - `pre.js` makes file names case-insensitive and accepts backslashes,
  as Windows does, since games rely on both. The engine runs from the game's
  `Bin/x64`, as on Windows, where scripts name files from (`../../Scripts/...`).
  A game's levels and music can take gigabytes, which the browser holds in memory,
  so a page may give them empty and the engine asks for each when it reads it
  (`Module.tenWebFetchFile`, `Module.tenWebReleaseFile`, see
  `Specific/Platform/Web/WebFiles.h`): the level loaded last and nothing else. A page
  that can give parts of a level (`Module.tenWebGetFileSize`, `Module.tenWebReadFile`)
  never holds one as a whole. Long WAV and Ogg tracks are read that way too, as they play.
  Texture uploads go to the main thread once 16 MB of them wait (there may be two such
  batches), rather than at the next frame, which loading a level's textures would hold back.

## Running

The page has to be cross-origin isolated (COOP and COEP headers) and secure, for
the engine's threads. Before calling `callMain(['-gamedir', '/games/<id>'])` it writes
the game's files into the engine's file system. See `ten-web` in the super repo
for a test page.
