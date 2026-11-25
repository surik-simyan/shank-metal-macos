#pragma once

#import <Metal/Metal.h>
#import <QuartzCore/CAMetalLayer.h>
#include <cstdint>
#include <dispatch/dispatch.h>
#include <string>
#include <unordered_map>
#include <vector>

#include "glsl_to_msl.h"

namespace shank2_metal {

static constexpr uint32_t kMaxFramesInFlight = 3;
static constexpr uint32_t kTransientRingBytesPerFrame = 32u * 1024u * 1024u; // 32 MB per frame
static constexpr uint32_t kMaxTextureUnits = 16;
static constexpr uint32_t kMaxVertexAttribs = 16;
static constexpr uint32_t kMaxColorAttachments = 4;

struct TextureObj {
    uint32_t glId = 0;
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t mipLevels = 1;
    uint32_t glInternalFormat = 0;
    MTLPixelFormat mtlFormat = MTLPixelFormatRGBA8Unorm;
    bool isCompressed = false;
    bool isDepth = false;
    bool hasStencil = false;
    MTLTextureSwizzleChannels swizzle = {
        MTLTextureSwizzleRed, MTLTextureSwizzleGreen,
        MTLTextureSwizzleBlue, MTLTextureSwizzleAlpha
    };

    // Sampler parameters
    uint32_t wrapS = 0x2901;     // GL_REPEAT
    uint32_t wrapT = 0x2901;     // GL_REPEAT
    uint32_t minFilter = 0x2601; // GL_LINEAR
    uint32_t magFilter = 0x2601; // GL_LINEAR
    float maxAnisotropy = 1.0f;

    id<MTLTexture> mtlTexture = nil;
    id<MTLTexture> mtlView = nil; // swizzled view if swizzle != identity
};

struct RenderbufferObj {
    uint32_t glId = 0;
    uint32_t width = 0;
    uint32_t height = 0;
    MTLPixelFormat mtlFormat = MTLPixelFormatDepth32Float_Stencil8;
    id<MTLTexture> mtlTexture = nil;
};

struct FBOAttachment {
    bool isRenderbuffer = false;
    uint32_t objectId = 0;
    uint32_t mipLevel = 0;
};

struct FramebufferObj {
    uint32_t id = 0;
    FBOAttachment color[kMaxColorAttachments];
    FBOAttachment depth;
    FBOAttachment stencil;
    uint32_t drawBuffers[kMaxColorAttachments] = {0x8CE0, 0, 0, 0}; // GL_COLOR_ATTACHMENT0
    uint32_t numDrawBuffers = 1;
};

struct BufferObj {
    uint32_t glId = 0;
    uint32_t usage = 0x88E4; // GL_STATIC_DRAW
    std::vector<uint8_t> data;
    id<MTLBuffer> staticMtlBuffer = nil;
    bool staticDirty = true;
    uint32_t uploadCount = 0;
    uint64_t lastDrawFrame = 0;
    uint64_t ringFrame = 0;
    uint32_t ringGen = 0;
    id<MTLBuffer> ringBuf = nil;
    uint32_t ringOff = 0;
    bool isMapped = false;
    uint32_t mapOffset = 0;
    uint32_t mapLength = 0;
    bool explicitFlush = false;
};

struct ShaderObj {
    uint32_t id = 0;
    uint32_t glType = 0; // GL_VERTEX_SHADER or GL_FRAGMENT_SHADER
    std::string source;
    bool compiled = false;
    std::string infoLog;
};

struct ProgramObj {
    uint32_t glId = 0;
    uint32_t vsShaderId = 0;
    uint32_t fsShaderId = 0;
    std::unordered_map<std::string, int> preLinkAttribLocations;

    bool linked = false;
    std::string infoLog;
    TranspiledProgram transpiled;

    id<MTLLibrary> mtlLibrary = nil;
    id<MTLFunction> vertexFunc = nil;
    id<MTLFunction> fragmentFunc = nil;

    // CPU-side current uniform values
    std::vector<uint8_t> vsUniformData;
    std::vector<uint8_t> fsUniformData;
};

struct VertexAttribState {
    bool enabled = false;
    int size = 4;
    uint32_t type = 0x1406; // GL_FLOAT
    bool normalized = false;
    uint32_t stride = 0;
    const void* pointer = nullptr;
    uint32_t bufferId = 0;
};

struct SysUniformsGPU {
    float flipY;
    int32_t alphaTestFunc;
    float alphaTestRef;
    float _pad0;
    float rtSize[2];
    float _pad1[2];
};

struct MetalContext {
    id<MTLDevice> device = nil;
    id<MTLCommandQueue> commandQueue = nil;
    CAMetalLayer* metalLayer = nil;
    void* sdlWindow = nullptr;
    void* sdlMetalView = nullptr;
    uint32_t gameWinW = 1280;
    uint32_t gameWinH = 720;
    uint32_t actualWinW = 1280;
    uint32_t actualWinH = 720;

    id<CAMetalDrawable> currentDrawable = nil;
    id<MTLTexture> defaultDepthStencil = nil;
    uint32_t defaultDepthW = 0;
    uint32_t defaultDepthH = 0;

    id<MTLCommandBuffer> currentCmdBuf = nil;
    id<MTLRenderCommandEncoder> currentEncoder = nil;
    uint32_t encoderFboId = 0;
    bool encoderHasPendingClear = false;

    // Triple-buffered transient ring
    dispatch_semaphore_t frameSem = nil;
    id<MTLBuffer> ringBuffers[kMaxFramesInFlight] = {nil, nil, nil};
    uint8_t* ringPtrs[kMaxFramesInFlight] = {nullptr, nullptr, nullptr};
    uint32_t ringIndex = 0;
    uint32_t ringOffset = 0;

    // Blit pipeline for glBlitFramebufferEXT
    id<MTLRenderPipelineState> blitPipelineRGBA8 = nil;
    id<MTLRenderPipelineState> blitPipelineBGRA8 = nil;
    id<MTLRenderPipelineState> blitPipelineRGBA16F = nil;
    id<MTLSamplerState> blitSamplerNearest = nil;
    id<MTLSamplerState> blitSamplerLinear = nil;

    // Resource maps
    uint32_t nextId = 1;
    std::unordered_map<uint32_t, TextureObj> textures;
    std::unordered_map<uint32_t, RenderbufferObj> renderbuffers;
    std::unordered_map<uint32_t, FramebufferObj> fbos;
    std::unordered_map<uint32_t, BufferObj> buffers;
    std::unordered_map<uint32_t, ShaderObj> shaders;
    std::unordered_map<uint32_t, ProgramObj> programs;

    // Caches
    std::unordered_map<uint64_t, id<MTLRenderPipelineState>> pipelineCache;
    std::unordered_map<uint64_t, id<MTLDepthStencilState>> depthStencilCache;
    std::unordered_map<uint64_t, id<MTLSamplerState>> samplerCache;
    id<MTLTexture> dummyBlackTexture = nil;

    // Current GL state
    uint32_t activeTextureUnit = 0;
    uint32_t clientActiveTextureUnit = 0;
    uint32_t boundTextures2D[kMaxTextureUnits] = {0};
    uint32_t boundArrayBuffer = 0;
    uint32_t boundElementArrayBuffer = 0;
    uint32_t boundDrawFbo = 0;
    uint32_t boundReadFbo = 0;
    uint32_t boundRenderbuffer = 0;
    uint32_t currentProgram = 0;
    uint32_t unpackAlignment = 4;
    uint32_t unpackRowLength = 0;
    uint32_t unpackSkipRows = 0;
    uint32_t unpackSkipPixels = 0;
    VertexAttribState attribs[kMaxVertexAttribs];
    float defaultVertexAttribs[kMaxVertexAttribs][4] = {
        {0,0,0,1},{0,0,0,1},{0,0,0,1},{0,0,0,1},
        {0,0,0,1},{0,0,0,1},{0,0,0,1},{0,0,0,1},
        {0,0,0,1},{0,0,0,1},{0,0,0,1},{0,0,0,1},
        {0,0,0,1},{0,0,0,1},{0,0,0,1},{0,0,0,1}
    };

    int viewportX = 0, viewportY = 0, viewportW = 1280, viewportH = 720;
    int scissorX = 0, scissorY = 0, scissorW = 1280, scissorH = 720;
    bool scissorEnabled = false;

    float clearColor[4] = {0, 0, 0, 1};
    double clearDepth = 1.0;
    int clearStencil = 0;

    bool blendEnabled = false;
    uint32_t blendSrcRGB = 1;   // GL_ONE
    uint32_t blendDstRGB = 0;   // GL_ZERO
    uint32_t blendEqRGB = 0x8006; // GL_FUNC_ADD
    uint32_t blendSrcA = 1;
    uint32_t blendDstA = 0;
    uint32_t blendEqA = 0x8006;

    bool depthTestEnabled = false;
    bool depthWriteEnabled = true;
    uint32_t depthFunc = 0x0201; // GL_LESS
    double depthRangeNear = 0.0;
    double depthRangeFar = 1.0;

    bool stencilTestEnabled = false;
    uint32_t stencilFunc = 0x0207; // GL_ALWAYS
    int32_t stencilRef = 0;
    uint32_t stencilValueMask = 0xFFFFFFFFu;
    uint32_t stencilWriteMask = 0xFFFFFFFFu;
    uint32_t stencilFailOp = 0x1E00;  // GL_KEEP
    uint32_t stencilZFailOp = 0x1E00; // GL_KEEP
    uint32_t stencilZPassOp = 0x1E00; // GL_KEEP

    bool alphaTestEnabled = false;
    uint32_t alphaTestFunc = 0x0207; // GL_ALWAYS
    float alphaTestRef = 0.0f;

    bool cullFaceEnabled = false;
    uint32_t cullFaceMode = 0x0405; // GL_BACK
    uint32_t frontFace = 0x0901;    // GL_CCW

    bool colorMask[4] = {true, true, true, true};
    uint32_t defaultDrawBuffer = 0x0405; // GL_BACK

    uint32_t lastError = 0;
    uint64_t frameCount = 0;
    uint64_t drawCallCount = 0;
    uint64_t lastFrameNs = 0;
    double winMinMs = 1e9;
    double winMaxMs = 0.0;
    double winSumMs = 0.0;
    uint32_t winFrames = 0;
    bool debugLog = false;
    bool dumpShaders = false;

    // Encoder-lifetime Metal state cache (reset whenever encoder starts/ends)
    id<MTLRenderPipelineState> boundPSO = nil;
    id<MTLDepthStencilState> boundDepthStencil = nil;
    uint32_t boundStencilRef = 0xFFFFFFFFu;
    uint32_t boundCullMode = 0xFFFFFFFFu;
    uint32_t boundFrontFacing = 0xFFFFFFFFu;
    bool boundViewportValid = false;
    MTLViewport boundViewport{};
    bool boundScissorValid = false;
    MTLScissorRect boundScissor{};
    id<MTLTexture> boundFragTex[kMaxTextureUnits] = {nil};
    id<MTLSamplerState> boundFragSampler[kMaxTextureUnits] = {nil};
};

MetalContext& GetMetalContext();
void InitMetalContext(void* sdlWindow, CAMetalLayer* layer);
void ResizeMetalDrawable(uint32_t width, uint32_t height);
void PresentMetalFrame();
void* LookupMetalGLProc(const char* name);

} // namespace shank2_metal
