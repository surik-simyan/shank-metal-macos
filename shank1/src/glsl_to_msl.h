#pragma once

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace shank2_metal {

enum class ShaderStage {
    Vertex = 0,
    Fragment = 1
};

enum class UniformType {
    Float,
    Vec2,
    Vec3,
    Vec4,
    Int,
    IVec2,
    IVec3,
    IVec4,
    Bool,
    BVec2,
    BVec3,
    BVec4,
    Mat2,
    Mat3,
    Mat4,
    Sampler2D
};

struct ReflectedAttribute {
    std::string name;
    std::string glslType;
    int location = -1;
};

struct ReflectedUniform {
    std::string name;
    UniformType type = UniformType::Float;
    uint32_t arrayCount = 1; // 1 for non-array
    uint32_t byteOffset = 0; // byte offset in stage uniform buffer (for non-sampler)
    uint32_t elemStride = 0; // byte stride per array element
    int samplerSlot = -1;    // Metal [[texture(N)]] / [[sampler(N)]] slot for Sampler2D
    ShaderStage stage = ShaderStage::Vertex;
};

struct ProgramUniformLocation {
    bool isSampler = false;
    int samplerIndex = -1; // index into ProgramReflection::samplers
    bool hasVS = false;
    uint32_t vsOffset = 0;
    UniformType vsType = UniformType::Float;
    uint32_t vsArrayRemaining = 1;
    uint32_t vsStride = 0;
    bool hasPS = false;
    uint32_t psOffset = 0;
    UniformType psType = UniformType::Float;
    uint32_t psArrayRemaining = 1;
    uint32_t psStride = 0;
};

struct ProgramSamplerBinding {
    std::string name;
    int vsSlot = -1; // Metal texture/sampler slot in VS (-1 if unused in VS)
    int psSlot = -1; // Metal texture/sampler slot in PS (-1 if unused in PS)
    int boundTextureUnit = 0; // set by glUniform1i
};

struct TranspiledProgram {
    bool success = false;
    std::string errorLog;
    std::string mslSource; // Combined MSL source containing vertex_main & fragment_main

    std::vector<ReflectedAttribute> attributes;
    uint32_t vsUniformBufferSize = 0;
    uint32_t psUniformBufferSize = 0;

    std::vector<ProgramUniformLocation> uniformLocations;
    std::unordered_map<std::string, int> uniformNameToLocation;
    std::vector<ProgramSamplerBinding> samplers;
    uint32_t numColorOutputs = 1;
};

TranspiledProgram TranspileGLSLProgramToMSL(
    const std::string& vertexGLSL,
    const std::string& fragmentGLSL,
    const std::unordered_map<std::string, int>& explicitAttribLocations);

} // namespace shank2_metal
