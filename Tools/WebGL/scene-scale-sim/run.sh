#!/bin/sh
# Plays the control of the 3D scene's size (WebGL2SceneScale.cpp) against a simulated display and graphics
# chip, and prints what it does: getting warm, held up by scripts or the engine, 120 Hz. For a change to it,
# as a real machine is never the same twice. Needs a C++ compiler, or em++ and node.
cd "$(dirname "$0")" || exit 1
engine=../../../TombEngine
out=$(mktemp -d)
sources="sim.cpp $engine/Renderer/Native/WebGL2/WebGL2SceneScale.cpp"
flags="-O1 -std=c++17 -DSDL_PLATFORM_EMSCRIPTEN -Istub -I$engine"
if command -v c++ > /dev/null; then
    c++ $flags $sources -o "$out/sim" && "$out/sim" "$@"
else
    em++ $flags $sources -o "$out/sim.js" && node "$out/sim.js" "$@"
fi
rm -r "$out"
