// Where the Direct3D 12 renderer gets shader bytecode from.
//
// Release builds embed bytecode compiled at build time by dxc (the GDK's own
// dxc for Xbox). Development builds on a machine with no shader compiler
// compile the embedded HLSL when the renderer starts, with D3DCompile; that
// path does not exist on the console.
#pragma once

#include <cstddef>
#include <string>

namespace omni {

enum class ShaderStage { Vertex, Pixel };

struct ShaderBytecode {
  const void* data = nullptr;
  size_t size = 0;
};

/** Bytecode for `shaders/<name>.hlsl`, entry point VSMain or PSMain. The pointer stays valid for the process. */
bool loadShader(const char* name, ShaderStage stage, ShaderBytecode* out, std::string* error);

}  // namespace omni
