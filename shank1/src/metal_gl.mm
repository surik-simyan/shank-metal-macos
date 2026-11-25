#include "metal_state.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sys/stat.h>
#include <time.h>

namespace shank2_metal {

// GL constants
enum {
    kGL_FALSE = 0,
    kGL_TRUE = 1,
    kGL_NO_ERROR = 0,
    kGL_INVALID_ENUM = 0x0500,
    kGL_INVALID_VALUE = 0x0501,
    kGL_INVALID_OPERATION = 0x0502,

    kGL_POINTS = 0x0000,
    kGL_LINES = 0x0001,
    kGL_LINE_LOOP = 0x0002,
    kGL_LINE_STRIP = 0x0003,
    kGL_TRIANGLES = 0x0004,
    kGL_TRIANGLE_STRIP = 0x0005,
    kGL_TRIANGLE_FAN = 0x0006,
    kGL_QUADS = 0x0007,

    kGL_ZERO = 0,
    kGL_ONE = 1,
    kGL_SRC_COLOR = 0x0300,
    kGL_ONE_MINUS_SRC_COLOR = 0x0301,
    kGL_SRC_ALPHA = 0x0302,
    kGL_ONE_MINUS_SRC_ALPHA = 0x0303,
    kGL_DST_ALPHA = 0x0304,
    kGL_ONE_MINUS_DST_ALPHA = 0x0305,
    kGL_DST_COLOR = 0x0306,
    kGL_ONE_MINUS_DST_COLOR = 0x0307,
    kGL_SRC_ALPHA_SATURATE = 0x0308,

    kGL_FUNC_ADD = 0x8006,
    kGL_MIN = 0x8007,
    kGL_MAX = 0x8008,
    kGL_FUNC_SUBTRACT = 0x800A,
    kGL_FUNC_REVERSE_SUBTRACT = 0x800B,

    kGL_NEVER = 0x0200,
    kGL_LESS = 0x0201,
    kGL_EQUAL = 0x0202,
    kGL_LEQUAL = 0x0203,
    kGL_GREATER = 0x0204,
    kGL_NOTEQUAL = 0x0205,
    kGL_GEQUAL = 0x0206,
    kGL_ALWAYS = 0x0207,

    kGL_DEPTH_BUFFER_BIT = 0x00000100,
    kGL_STENCIL_BUFFER_BIT = 0x00000400,
    kGL_COLOR_BUFFER_BIT = 0x00004000,

    kGL_CULL_FACE = 0x0B44,
    kGL_DEPTH_TEST = 0x0B71,
    kGL_STENCIL_TEST = 0x0B90,
    kGL_ALPHA_TEST = 0x0BC0,
    kGL_BLEND = 0x0BE2,
    kGL_SCISSOR_TEST = 0x0C11,
    kGL_TEXTURE_2D = 0x0DE1,
    kGL_STENCIL_BITS = 0x0D57,
    kGL_ARRAY_BUFFER_BINDING = 0x8894,
    kGL_ELEMENT_ARRAY_BUFFER_BINDING = 0x8895,
    kGL_KEEP = 0x1E00,
    kGL_REPLACE = 0x1E01,
    kGL_INCR = 0x1E02,
    kGL_DECR = 0x1E03,
    kGL_INVERT = 0x150A,
    kGL_INCR_WRAP = 0x8507,
    kGL_DECR_WRAP = 0x8508,

    kGL_FRONT = 0x0404,
    kGL_BACK = 0x0405,
    kGL_FRONT_AND_BACK = 0x0408,
    kGL_CW = 0x0900,
    kGL_CCW = 0x0901,

    kGL_BYTE = 0x1400,
    kGL_UNSIGNED_BYTE = 0x1401,
    kGL_SHORT = 0x1402,
    kGL_UNSIGNED_SHORT = 0x1403,
    kGL_INT = 0x1404,
    kGL_UNSIGNED_INT = 0x1405,
    kGL_FLOAT = 0x1406,

    kGL_RED = 0x1903,
    kGL_RG = 0x8227,
    kGL_ALPHA = 0x1906,
    kGL_RGB = 0x1907,
    kGL_RGBA = 0x1908,
    kGL_LUMINANCE = 0x1909,
    kGL_LUMINANCE_ALPHA = 0x190A,
    kGL_BGRA = 0x80E1,
    kGL_DEPTH_COMPONENT = 0x1902,
    kGL_DEPTH_STENCIL = 0x84F9,
    kGL_UNSIGNED_INT_24_8 = 0x84FA,
    kGL_UNSIGNED_INT_8_8_8_8 = 0x8035,
    kGL_UNSIGNED_INT_8_8_8_8_REV = 0x8367,
    kGL_HALF_FLOAT = 0x140B,

    kGL_ALPHA8 = 0x803C,
    kGL_LUMINANCE8 = 0x8040,
    kGL_LUMINANCE8_ALPHA8 = 0x8045,
    kGL_RGB8 = 0x8051,
    kGL_RGBA8 = 0x8058,
    kGL_RGBA16F = 0x881A,
    kGL_R8 = 0x8229,
    kGL_DEPTH_COMPONENT24 = 0x81A6,
    kGL_DEPTH_COMPONENT32F = 0x8CAC,
    kGL_DEPTH24_STENCIL8 = 0x88F0,

    kGL_COMPRESSED_RGB_S3TC_DXT1_EXT = 0x83F0,
    kGL_COMPRESSED_RGBA_S3TC_DXT1_EXT = 0x83F1,
    kGL_COMPRESSED_RGBA_S3TC_DXT3_EXT = 0x83F2,
    kGL_COMPRESSED_RGBA_S3TC_DXT5_EXT = 0x83F3,

    kGL_NEAREST = 0x2600,
    kGL_LINEAR = 0x2601,
    kGL_NEAREST_MIPMAP_NEAREST = 0x2700,
    kGL_LINEAR_MIPMAP_NEAREST = 0x2701,
    kGL_NEAREST_MIPMAP_LINEAR = 0x2702,
    kGL_LINEAR_MIPMAP_LINEAR = 0x2703,

    kGL_TEXTURE_MAG_FILTER = 0x2800,
    kGL_TEXTURE_MIN_FILTER = 0x2801,
    kGL_TEXTURE_WRAP_S = 0x2802,
    kGL_TEXTURE_WRAP_T = 0x2803,
    kGL_TEXTURE_MAX_ANISOTROPY_EXT = 0x84FE,
    kGL_TEXTURE_MAX_LEVEL = 0x813D,
    kGL_REPEAT = 0x2901,
    kGL_CLAMP_TO_EDGE = 0x812F,
    kGL_MIRRORED_REPEAT = 0x8370,

    kGL_UNPACK_ROW_LENGTH = 0x0CF2,
    kGL_UNPACK_SKIP_ROWS = 0x0CF3,
    kGL_UNPACK_SKIP_PIXELS = 0x0CF4,
    kGL_UNPACK_ALIGNMENT = 0x0CF5,

    kGL_TEXTURE0 = 0x84C0,

    kGL_VENDOR = 0x1F00,
    kGL_RENDERER = 0x1F01,
    kGL_VERSION = 0x1F02,
    kGL_EXTENSIONS = 0x1F03,
    kGL_SHADING_LANGUAGE_VERSION = 0x8B8C,
    kGL_NUM_EXTENSIONS = 0x821D,

    kGL_VIEWPORT = 0x0BA2,
    kGL_MAX_TEXTURE_SIZE = 0x0D33,
    kGL_MAX_VERTEX_ATTRIBS = 0x8869,
    kGL_MAX_TEXTURE_IMAGE_UNITS = 0x8872,
    kGL_MAX_COMBINED_TEXTURE_IMAGE_UNITS = 0x8B4D,
    kGL_MAX_VERTEX_TEXTURE_IMAGE_UNITS = 0x8B4C,
    kGL_MAX_VERTEX_UNIFORM_COMPONENTS = 0x8B4A,
    kGL_MAX_FRAGMENT_UNIFORM_COMPONENTS = 0x8B49,
    kGL_MAX_DRAW_BUFFERS = 0x8824,
    kGL_MAX_COLOR_ATTACHMENTS_EXT = 0x8CDF,
    kGL_FRAMEBUFFER_BINDING_EXT = 0x8CA6,
    kGL_READ_FRAMEBUFFER_BINDING_EXT = 0x8CAA,

    kGL_ARRAY_BUFFER = 0x8892,
    kGL_ELEMENT_ARRAY_BUFFER = 0x8893,
    kGL_STATIC_DRAW = 0x88E4,
    kGL_DYNAMIC_DRAW = 0x88E8,
    kGL_STREAM_DRAW = 0x88E0,
    kGL_MAP_FLUSH_EXPLICIT_BIT = 0x0010,

    kGL_FRAGMENT_SHADER = 0x8B30,
    kGL_VERTEX_SHADER = 0x8B31,
    kGL_COMPILE_STATUS = 0x8B81,
    kGL_LINK_STATUS = 0x8B82,
    kGL_INFO_LOG_LENGTH = 0x8B84,
    kGL_ACTIVE_UNIFORMS = 0x8B86,
    kGL_ACTIVE_ATTRIBUTES = 0x8B89,

    kGL_FRAMEBUFFER_EXT = 0x8D40,
    kGL_READ_FRAMEBUFFER_EXT = 0x8CA8,
    kGL_DRAW_FRAMEBUFFER_EXT = 0x8CA9,
    kGL_RENDERBUFFER_EXT = 0x8D41,
    kGL_COLOR_ATTACHMENT0_EXT = 0x8CE0,
    kGL_DEPTH_ATTACHMENT_EXT = 0x8D00,
    kGL_STENCIL_ATTACHMENT_EXT = 0x8D20,
    kGL_DEPTH_STENCIL_ATTACHMENT = 0x821A,
    kGL_FRAMEBUFFER_COMPLETE_EXT = 0x8CD5,
};

static const char* kExtensionsList[] = {
    "GL_ARB_vertex_buffer_object",
    "GL_ARB_shader_objects",
    "GL_ARB_vertex_shader",
    "GL_ARB_fragment_shader",
    "GL_ARB_shading_language_100",
    "GL_EXT_framebuffer_object",
    "GL_EXT_framebuffer_blit",
    "GL_EXT_texture_compression_s3tc",
    "GL_ARB_texture_non_power_of_two",
    "GL_ARB_draw_buffers",
    "GL_ARB_map_buffer_range",
    "GL_APPLE_flush_buffer_range",
    "GL_ARB_multitexture",
    "GL_EXT_texture_filter_anisotropic",
    "GL_ARB_half_float_vertex",
};

MetalContext& GetMetalContext() {
    static MetalContext ctx;
    return ctx;
}

static uint32_t AlignUp(uint32_t v, uint32_t a) {
    return (v + a - 1) & ~(a - 1);
}

static uint64_t HashCombine(uint64_t h, uint64_t v) {
    h ^= v + 0x9e3779b97f4a7c15ULL + (h << 6) + (h >> 2);
    return h;
}

static void EnsureCommandBuffer() {
    auto& ctx = GetMetalContext();
    if (!ctx.currentCmdBuf) {
        dispatch_semaphore_wait(ctx.frameSem, DISPATCH_TIME_FOREVER);
        ctx.ringOffset = 0;
        ctx.currentCmdBuf = [ctx.commandQueue commandBuffer];
        uint32_t slot = ctx.ringIndex;
        (void)slot;
        dispatch_semaphore_t sem = ctx.frameSem;
        [ctx.currentCmdBuf addCompletedHandler:^(id<MTLCommandBuffer>) {
            dispatch_semaphore_signal(sem);
        }];
    }
}

static void ResetEncoderStateCache(MetalContext& ctx) {
    ctx.boundPSO = nil;
    ctx.boundDepthStencil = nil;
    ctx.boundStencilRef = 0xFFFFFFFFu;
    ctx.boundCullMode = 0xFFFFFFFFu;
    ctx.boundFrontFacing = 0xFFFFFFFFu;
    ctx.boundViewportValid = false;
    ctx.boundScissorValid = false;
    for (uint32_t i = 0; i < kMaxTextureUnits; i++) {
        ctx.boundFragTex[i] = nil;
        ctx.boundFragSampler[i] = nil;
    }
}

static void EndCurrentEncoder() {
    auto& ctx = GetMetalContext();
    if (ctx.currentEncoder) {
        [ctx.currentEncoder endEncoding];
        ctx.currentEncoder = nil;
        ResetEncoderStateCache(ctx);
    }
}

static uint32_t AllocateTransient(uint32_t bytes, uint32_t align, id<MTLBuffer> __strong& outBuf, uint32_t& outOffset) {
    auto& ctx = GetMetalContext();
    EnsureCommandBuffer();
    uint32_t off = AlignUp(ctx.ringOffset, std::max(align, 16u));
    if (off + bytes <= kTransientRingBytesPerFrame) {
        ctx.ringOffset = off + bytes;
        outBuf = ctx.ringBuffers[ctx.ringIndex];
        outOffset = off;
        return 1;
    }
    // Fallback dedicated shared buffer if ring exhausted
    outBuf = [ctx.device newBufferWithLength:bytes options:MTLResourceStorageModeShared];
    outOffset = 0;
    return 0;
}

static id<MTLTexture> GetTextureForAttachment(const FBOAttachment& att) {
    auto& ctx = GetMetalContext();
    if (att.objectId == 0) return nil;
    if (att.isRenderbuffer) {
        auto it = ctx.renderbuffers.find(att.objectId);
        return (it != ctx.renderbuffers.end()) ? it->second.mtlTexture : nil;
    } else {
        auto it = ctx.textures.find(att.objectId);
        return (it != ctx.textures.end()) ? it->second.mtlTexture : nil;
    }
}

static void GetCurrentRTInfo(
    uint32_t fboId,
    id<MTLTexture> __strong outColors[kMaxColorAttachments],
    uint32_t& outColorCount,
    id<MTLTexture> __strong& outDepth,
    id<MTLTexture> __strong& outStencil,
    uint32_t& outW,
    uint32_t& outH) {
    auto& ctx = GetMetalContext();
    outColorCount = 0;
    outDepth = nil;
    outStencil = nil;
    outW = (uint32_t)ctx.metalLayer.drawableSize.width;
    outH = (uint32_t)ctx.metalLayer.drawableSize.height;

    if (fboId == 0) {
        if (!ctx.currentDrawable) {
            ctx.currentDrawable = [ctx.metalLayer nextDrawable];
        }
        if (ctx.currentDrawable) {
            id<MTLTexture> tex = ctx.currentDrawable.texture;
            outColors[outColorCount++] = tex;
            outW = (uint32_t)tex.width;
            outH = (uint32_t)tex.height;
        }
        if (outW > 0 && outH > 0) {
            if (!ctx.defaultDepthStencil || ctx.defaultDepthW != outW || ctx.defaultDepthH != outH) {
                @autoreleasepool {
                    MTLTextureDescriptor* desc = [MTLTextureDescriptor
                        texture2DDescriptorWithPixelFormat:MTLPixelFormatDepth32Float_Stencil8
                                                     width:outW
                                                    height:outH
                                                 mipmapped:NO];
                    desc.storageMode = MTLStorageModePrivate;
                    desc.usage = MTLTextureUsageRenderTarget;
                    ctx.defaultDepthStencil = [ctx.device newTextureWithDescriptor:desc];
                }
                ctx.defaultDepthW = outW;
                ctx.defaultDepthH = outH;
            }
            outDepth = ctx.defaultDepthStencil;
            outStencil = ctx.defaultDepthStencil;
        }
        return;
    }

    auto it = ctx.fbos.find(fboId);
    if (it == ctx.fbos.end()) return;
    const auto& fbo = it->second;

    uint32_t n = std::max(1u, std::min(fbo.numDrawBuffers, kMaxColorAttachments));
    for (uint32_t i = 0; i < n; i++) {
        uint32_t db = fbo.drawBuffers[i];
        int attIdx = (db >= kGL_COLOR_ATTACHMENT0_EXT && db < kGL_COLOR_ATTACHMENT0_EXT + kMaxColorAttachments)
                         ? (int)(db - kGL_COLOR_ATTACHMENT0_EXT)
                         : (int)i;
        id<MTLTexture> t = GetTextureForAttachment(fbo.color[attIdx]);
        if (t && outColorCount < kMaxColorAttachments) {
            outColors[outColorCount++] = t;
            outW = (uint32_t)t.width;
            outH = (uint32_t)t.height;
        }
    }
    // If drawBuffers was 0 or GL_NONE, still find a color attachment or depth attachment for dimensions
    if (outColorCount == 0) {
        for (uint32_t i = 0; i < kMaxColorAttachments; i++) {
            id<MTLTexture> t = GetTextureForAttachment(fbo.color[i]);
            if (t) {
                outW = (uint32_t)t.width;
                outH = (uint32_t)t.height;
                break;
            }
        }
    }
    outDepth = GetTextureForAttachment(fbo.depth);
    outStencil = GetTextureForAttachment(fbo.stencil);
    if (outDepth && outColorCount == 0) {
        outW = (uint32_t)outDepth.width;
        outH = (uint32_t)outDepth.height;
    }
    if (outDepth && (outDepth.pixelFormat == MTLPixelFormatDepth32Float_Stencil8 ||
                     outDepth.pixelFormat == MTLPixelFormatX32_Stencil8)) {
        if (!outStencil) outStencil = outDepth;
    }
}

static bool EnsureRenderEncoder(bool forClear = false, uint32_t clearMask = 0) {
    auto& ctx = GetMetalContext();
    EnsureCommandBuffer();

    if (ctx.currentEncoder && ctx.encoderFboId == ctx.boundDrawFbo && !forClear) {
        return true;
    }
    if (ctx.currentEncoder && (ctx.encoderFboId != ctx.boundDrawFbo || forClear)) {
        EndCurrentEncoder();
    }

    @autoreleasepool {
        id<MTLTexture> colors[kMaxColorAttachments];
        uint32_t colorCount = 0;
        id<MTLTexture> depthTex = nil;
        id<MTLTexture> stencilTex = nil;
        uint32_t rtW = 0, rtH = 0;
        GetCurrentRTInfo(ctx.boundDrawFbo, colors, colorCount, depthTex, stencilTex, rtW, rtH);
        if (colorCount == 0 && !depthTex) {
            return false;
        }

        MTLRenderPassDescriptor* rpd = [MTLRenderPassDescriptor renderPassDescriptor];
        for (uint32_t i = 0; i < colorCount; i++) {
            rpd.colorAttachments[i].texture = colors[i];
            if (forClear && (clearMask & kGL_COLOR_BUFFER_BIT)) {
                rpd.colorAttachments[i].loadAction = MTLLoadActionClear;
                rpd.colorAttachments[i].clearColor = MTLClearColorMake(
                    ctx.clearColor[0], ctx.clearColor[1], ctx.clearColor[2], ctx.clearColor[3]);
            } else {
                rpd.colorAttachments[i].loadAction = MTLLoadActionLoad;
            }
            rpd.colorAttachments[i].storeAction = MTLStoreActionStore;
        }
        if (depthTex) {
            rpd.depthAttachment.texture = depthTex;
            if (forClear && (clearMask & kGL_DEPTH_BUFFER_BIT)) {
                rpd.depthAttachment.loadAction = MTLLoadActionClear;
                rpd.depthAttachment.clearDepth = ctx.clearDepth;
            } else {
                rpd.depthAttachment.loadAction = MTLLoadActionLoad;
            }
            rpd.depthAttachment.storeAction = MTLStoreActionStore;
        }
        if (stencilTex && (stencilTex.pixelFormat == MTLPixelFormatDepth32Float_Stencil8 ||
                           stencilTex.pixelFormat == MTLPixelFormatStencil8)) {
            rpd.stencilAttachment.texture = stencilTex;
            if (forClear && (clearMask & kGL_STENCIL_BUFFER_BIT)) {
                rpd.stencilAttachment.loadAction = MTLLoadActionClear;
                rpd.stencilAttachment.clearStencil = (uint32_t)ctx.clearStencil;
            } else {
                rpd.stencilAttachment.loadAction = MTLLoadActionLoad;
            }
            rpd.stencilAttachment.storeAction = MTLStoreActionStore;
        }

        ctx.currentEncoder = [ctx.currentCmdBuf renderCommandEncoderWithDescriptor:rpd];
        ctx.encoderFboId = ctx.boundDrawFbo;
        ResetEncoderStateCache(ctx);
    }
    return ctx.currentEncoder != nil;
}

static void EnsureDummyTextureAndBlitPipelines() {
    auto& ctx = GetMetalContext();
    if (!ctx.dummyBlackTexture) {
        MTLTextureDescriptor* td = [MTLTextureDescriptor
            texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm
                                         width:1
                                        height:1
                                     mipmapped:NO];
        td.usage = MTLTextureUsageShaderRead;
        ctx.dummyBlackTexture = [ctx.device newTextureWithDescriptor:td];
        uint32_t zero = 0xFF000000u;
        [ctx.dummyBlackTexture replaceRegion:MTLRegionMake2D(0, 0, 1, 1)
                                 mipmapLevel:0
                                   withBytes:&zero
                                 bytesPerRow:4];
    }
    if (!ctx.blitPipelineBGRA8) {
        NSString* src = @R"MSL(
#include <metal_stdlib>
using namespace metal;
struct BlitOut {
    float4 pos [[position]];
    float2 uv;
};
struct BlitParams {
    float4 srcRect; // u0, v0, u1, v1
};
vertex BlitOut blit_vs(uint vid [[vertex_id]], constant BlitParams& p [[buffer(0)]]) {
    float2 corners[4] = { float2(-1,-1), float2(1,-1), float2(-1,1), float2(1,1) };
    float2 uvs[4] = {
        float2(p.srcRect.x, p.srcRect.w),
        float2(p.srcRect.z, p.srcRect.w),
        float2(p.srcRect.x, p.srcRect.y),
        float2(p.srcRect.z, p.srcRect.y)
    };
    BlitOut o;
    o.pos = float4(corners[vid], 0.0, 1.0);
    o.uv = uvs[vid];
    return o;
}
fragment float4 blit_fs(BlitOut in [[stage_in]], texture2d<float> tex [[texture(0)]], sampler smp [[sampler(0)]]) {
    return tex.sample(smp, in.uv);
}
)MSL";
        NSError* err = nil;
        id<MTLLibrary> lib = [ctx.device newLibraryWithSource:src options:nil error:&err];
        id<MTLFunction> vs = [lib newFunctionWithName:@"blit_vs"];
        id<MTLFunction> fs = [lib newFunctionWithName:@"blit_fs"];

        auto makeBlitPSO = [&](MTLPixelFormat fmt) {
            MTLRenderPipelineDescriptor* p = [[MTLRenderPipelineDescriptor alloc] init];
            p.vertexFunction = vs;
            p.fragmentFunction = fs;
            p.colorAttachments[0].pixelFormat = fmt;
            return [ctx.device newRenderPipelineStateWithDescriptor:p error:nil];
        };
        ctx.blitPipelineBGRA8 = makeBlitPSO(MTLPixelFormatBGRA8Unorm);
        ctx.blitPipelineRGBA8 = makeBlitPSO(MTLPixelFormatRGBA8Unorm);
        ctx.blitPipelineRGBA16F = makeBlitPSO(MTLPixelFormatRGBA16Float);

        MTLSamplerDescriptor* sd = [[MTLSamplerDescriptor alloc] init];
        sd.minFilter = MTLSamplerMinMagFilterNearest;
        sd.magFilter = MTLSamplerMinMagFilterNearest;
        ctx.blitSamplerNearest = [ctx.device newSamplerStateWithDescriptor:sd];
        sd.minFilter = MTLSamplerMinMagFilterLinear;
        sd.magFilter = MTLSamplerMinMagFilterLinear;
        ctx.blitSamplerLinear = [ctx.device newSamplerStateWithDescriptor:sd];
    }
}

void InitMetalContext(void* sdlWindow, CAMetalLayer* layer) {
    auto& ctx = GetMetalContext();
    if (!ctx.device) {
        ctx.device = MTLCreateSystemDefaultDevice();
        ctx.commandQueue = [ctx.device newCommandQueue];
        ctx.frameSem = dispatch_semaphore_create(kMaxFramesInFlight);
        for (uint32_t i = 0; i < kMaxFramesInFlight; i++) {
            ctx.ringBuffers[i] = [ctx.device newBufferWithLength:kTransientRingBytesPerFrame
                                                         options:MTLResourceStorageModeShared];
            ctx.ringPtrs[i] = (uint8_t*)[ctx.ringBuffers[i] contents];
        }
        const char* logEnv = std::getenv("SHANK1_METAL_DEBUG");
        if (!logEnv || std::atoi(logEnv) == 0) logEnv = std::getenv("SHANK1_METAL_LOG");
        if (!logEnv || std::atoi(logEnv) == 0) logEnv = std::getenv("SHANK2_METAL_LOG");
        if (logEnv && std::atoi(logEnv) != 0) ctx.debugLog = true;
        const char* dumpEnv = std::getenv("SHANK2_METAL_DUMP_SHADERS");
        ctx.dumpShaders = (dumpEnv && std::atoi(dumpEnv) != 0);
        if (ctx.dumpShaders) {
            mkdir("/tmp/shank2_metal_shaders", 0755);
        }
        EnsureDummyTextureAndBlitPipelines();
        if (ctx.debugLog) {
            fprintf(stderr, "[Shank2Metal] Initialized Metal device: %s\n", [ctx.device.name UTF8String]);
        }
    }
    ctx.sdlWindow = sdlWindow;
    ctx.metalLayer = layer;
    layer.device = ctx.device;
    layer.pixelFormat = MTLPixelFormatBGRA8Unorm;
    layer.framebufferOnly = NO;
    layer.maximumDrawableCount = kMaxFramesInFlight;
}

void ResizeMetalDrawable(uint32_t width, uint32_t height) {
    auto& ctx = GetMetalContext();
    if (ctx.metalLayer && width > 0 && height > 0) {
        ctx.actualWinW = width;
        ctx.actualWinH = height;
        ctx.metalLayer.drawableSize = CGSizeMake(width, height);
    }
}

void PresentMetalFrame() {
    auto& ctx = GetMetalContext();
    if (!ctx.metalLayer) return;

    EndCurrentEncoder();
    if (!ctx.currentCmdBuf && ctx.currentDrawable) {
        EnsureCommandBuffer();
    }
    if (ctx.currentCmdBuf) {
        if (ctx.currentDrawable) {
            [ctx.currentCmdBuf presentDrawable:ctx.currentDrawable];
        }
        [ctx.currentCmdBuf commit];
        ctx.currentCmdBuf = nil;
        ctx.currentDrawable = nil;
        ctx.ringIndex = (ctx.ringIndex + 1) % kMaxFramesInFlight;
        ctx.ringOffset = 0;
        ctx.frameCount++;

        uint64_t nowNs = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
        if (ctx.lastFrameNs != 0) {
            double dtMs = static_cast<double>(nowNs - ctx.lastFrameNs) / 1e6;
            if (dtMs < ctx.winMinMs) ctx.winMinMs = dtMs;
            if (dtMs > ctx.winMaxMs) ctx.winMaxMs = dtMs;
            ctx.winSumMs += dtMs;
            ctx.winFrames++;
        }
        ctx.lastFrameNs = nowNs;

        if (ctx.debugLog && (ctx.frameCount <= 5 || (ctx.frameCount % 60) == 0)) {
            if (ctx.winFrames > 0 && (ctx.frameCount % 60) == 0) {
                double avgMs = ctx.winSumMs / ctx.winFrames;
                double fps = (avgMs > 0.0) ? (1000.0 / avgMs) : 0.0;
                fprintf(stderr, "[Shank1Metal] Frame %llu (%.1f FPS, ms min/avg/max=%.1f/%.1f/%.1f, drawCalls=%llu, PSOs=%zu)\n",
                        (unsigned long long)ctx.frameCount, fps, ctx.winMinMs, avgMs, ctx.winMaxMs,
                        (unsigned long long)ctx.drawCallCount, ctx.pipelineCache.size());
                ctx.winMinMs = 1e9;
                ctx.winMaxMs = 0.0;
                ctx.winSumMs = 0.0;
                ctx.winFrames = 0;
            } else {
                fprintf(stderr, "[Shank1Metal] Frame %llu presented (total drawCalls=%llu, PSOs=%zu)\n",
                        (unsigned long long)ctx.frameCount,
                        (unsigned long long)ctx.drawCallCount,
                        ctx.pipelineCache.size());
            }
        }
    }
}

// ============================================================================
// Pixel format & Metal enum conversions
// ============================================================================

static MTLBlendFactor ToMTLBlendFactor(uint32_t f) {
    switch (f) {
        case kGL_ZERO: return MTLBlendFactorZero;
        case kGL_ONE: return MTLBlendFactorOne;
        case kGL_SRC_COLOR: return MTLBlendFactorSourceColor;
        case kGL_ONE_MINUS_SRC_COLOR: return MTLBlendFactorOneMinusSourceColor;
        case kGL_SRC_ALPHA: return MTLBlendFactorSourceAlpha;
        case kGL_ONE_MINUS_SRC_ALPHA: return MTLBlendFactorOneMinusSourceAlpha;
        case kGL_DST_ALPHA: return MTLBlendFactorDestinationAlpha;
        case kGL_ONE_MINUS_DST_ALPHA: return MTLBlendFactorOneMinusDestinationAlpha;
        case kGL_DST_COLOR: return MTLBlendFactorDestinationColor;
        case kGL_ONE_MINUS_DST_COLOR: return MTLBlendFactorOneMinusDestinationColor;
        case kGL_SRC_ALPHA_SATURATE: return MTLBlendFactorSourceAlphaSaturated;
        default: return MTLBlendFactorOne;
    }
}

static MTLBlendOperation ToMTLBlendOp(uint32_t eq) {
    switch (eq) {
        case kGL_FUNC_ADD: return MTLBlendOperationAdd;
        case kGL_FUNC_SUBTRACT: return MTLBlendOperationSubtract;
        case kGL_FUNC_REVERSE_SUBTRACT: return MTLBlendOperationReverseSubtract;
        case kGL_MIN: return MTLBlendOperationMin;
        case kGL_MAX: return MTLBlendOperationMax;
        default: return MTLBlendOperationAdd;
    }
}

static MTLCompareFunction ToMTLCompare(uint32_t fn) {
    switch (fn) {
        case kGL_NEVER: return MTLCompareFunctionNever;
        case kGL_LESS: return MTLCompareFunctionLess;
        case kGL_EQUAL: return MTLCompareFunctionEqual;
        case kGL_LEQUAL: return MTLCompareFunctionLessEqual;
        case kGL_GREATER: return MTLCompareFunctionGreater;
        case kGL_NOTEQUAL: return MTLCompareFunctionNotEqual;
        case kGL_GEQUAL: return MTLCompareFunctionGreaterEqual;
        case kGL_ALWAYS: return MTLCompareFunctionAlways;
        default: return MTLCompareFunctionLess;
    }
}

static MTLSamplerAddressMode ToMTLAddressMode(uint32_t wrap) {
    switch (wrap) {
        case kGL_CLAMP_TO_EDGE: return MTLSamplerAddressModeClampToEdge;
        case kGL_MIRRORED_REPEAT: return MTLSamplerAddressModeMirrorRepeat;
        case kGL_REPEAT:
        default: return MTLSamplerAddressModeRepeat;
    }
}

static MTLVertexFormat ToMTLVertexFormat(uint32_t type, int size, bool normalized, uint32_t& outByteSize) {
    switch (type) {
        case kGL_FLOAT:
            outByteSize = 4 * size;
            switch (size) {
                case 1: return MTLVertexFormatFloat;
                case 2: return MTLVertexFormatFloat2;
                case 3: return MTLVertexFormatFloat3;
                case 4: return MTLVertexFormatFloat4;
            }
            break;
        case kGL_UNSIGNED_BYTE:
            outByteSize = 1 * size;
            if (normalized) {
                switch (size) {
                    case 1: return MTLVertexFormatUCharNormalized;
                    case 2: return MTLVertexFormatUChar2Normalized;
                    case 3: return MTLVertexFormatUChar3Normalized;
                    case 4: return MTLVertexFormatUChar4Normalized;
                }
            } else {
                switch (size) {
                    case 1: return MTLVertexFormatUChar;
                    case 2: return MTLVertexFormatUChar2;
                    case 3: return MTLVertexFormatUChar3;
                    case 4: return MTLVertexFormatUChar4;
                }
            }
            break;
        case kGL_BYTE:
            outByteSize = 1 * size;
            if (normalized) {
                switch (size) {
                    case 1: return MTLVertexFormatCharNormalized;
                    case 2: return MTLVertexFormatChar2Normalized;
                    case 3: return MTLVertexFormatChar3Normalized;
                    case 4: return MTLVertexFormatChar4Normalized;
                }
            } else {
                switch (size) {
                    case 1: return MTLVertexFormatChar;
                    case 2: return MTLVertexFormatChar2;
                    case 3: return MTLVertexFormatChar3;
                    case 4: return MTLVertexFormatChar4;
                }
            }
            break;
        case kGL_SHORT:
            outByteSize = 2 * size;
            if (normalized) {
                switch (size) {
                    case 1: return MTLVertexFormatShortNormalized;
                    case 2: return MTLVertexFormatShort2Normalized;
                    case 3: return MTLVertexFormatShort3Normalized;
                    case 4: return MTLVertexFormatShort4Normalized;
                }
            } else {
                switch (size) {
                    case 1: return MTLVertexFormatShort;
                    case 2: return MTLVertexFormatShort2;
                    case 3: return MTLVertexFormatShort3;
                    case 4: return MTLVertexFormatShort4;
                }
            }
            break;
        case kGL_UNSIGNED_SHORT:
            outByteSize = 2 * size;
            if (normalized) {
                switch (size) {
                    case 1: return MTLVertexFormatUShortNormalized;
                    case 2: return MTLVertexFormatUShort2Normalized;
                    case 3: return MTLVertexFormatUShort3Normalized;
                    case 4: return MTLVertexFormatUShort4Normalized;
                }
            } else {
                switch (size) {
                    case 1: return MTLVertexFormatUShort;
                    case 2: return MTLVertexFormatUShort2;
                    case 3: return MTLVertexFormatUShort3;
                    case 4: return MTLVertexFormatUShort4;
                }
            }
            break;
    }
    outByteSize = 16;
    return MTLVertexFormatFloat4;
}

static bool MapGLTextureFormat(uint32_t internalFormat, uint32_t format, uint32_t type,
                               MTLPixelFormat& outFmt, bool& outComp, bool& outDepth,
                               bool& outStencil, MTLTextureSwizzleChannels& outSwizzle,
                               bool& outExpandRGB) {
    outComp = false;
    outDepth = false;
    outStencil = false;
    outExpandRGB = false;
    outSwizzle = MTLTextureSwizzleChannelsMake(
        MTLTextureSwizzleRed, MTLTextureSwizzleGreen,
        MTLTextureSwizzleBlue, MTLTextureSwizzleAlpha);

    uint32_t eff = internalFormat ? internalFormat : format;
    if (eff == 1) eff = kGL_LUMINANCE8;
    else if (eff == 2) eff = kGL_LUMINANCE8_ALPHA8;
    else if (eff == 3) eff = kGL_RGB8;
    else if (eff == 4) eff = kGL_RGBA8;
    switch (eff) {
        case kGL_COMPRESSED_RGB_S3TC_DXT1_EXT:
        case kGL_COMPRESSED_RGBA_S3TC_DXT1_EXT:
            outFmt = MTLPixelFormatBC1_RGBA;
            outComp = true;
            return true;
        case kGL_COMPRESSED_RGBA_S3TC_DXT3_EXT:
            outFmt = MTLPixelFormatBC2_RGBA;
            outComp = true;
            return true;
        case kGL_COMPRESSED_RGBA_S3TC_DXT5_EXT:
            outFmt = MTLPixelFormatBC3_RGBA;
            outComp = true;
            return true;
        case kGL_RGBA16F:
            outFmt = MTLPixelFormatRGBA16Float;
            return true;
        case kGL_DEPTH_COMPONENT:
        case kGL_DEPTH_COMPONENT24:
        case kGL_DEPTH_COMPONENT32F:
            outFmt = MTLPixelFormatDepth32Float;
            outDepth = true;
            return true;
        case kGL_DEPTH_STENCIL:
        case kGL_DEPTH24_STENCIL8:
            outFmt = MTLPixelFormatDepth32Float_Stencil8;
            outDepth = true;
            outStencil = true;
            return true;
        case kGL_LUMINANCE:
        case kGL_LUMINANCE8:
            outFmt = MTLPixelFormatR8Unorm;
            outSwizzle = MTLTextureSwizzleChannelsMake(
                MTLTextureSwizzleRed, MTLTextureSwizzleRed,
                MTLTextureSwizzleRed, MTLTextureSwizzleOne);
            return true;
        case kGL_ALPHA:
        case kGL_ALPHA8:
            outFmt = MTLPixelFormatR8Unorm;
            outSwizzle = MTLTextureSwizzleChannelsMake(
                MTLTextureSwizzleZero, MTLTextureSwizzleZero,
                MTLTextureSwizzleZero, MTLTextureSwizzleRed);
            return true;
        case kGL_RED:
        case kGL_R8:
            outFmt = MTLPixelFormatR8Unorm;
            return true;
        case kGL_LUMINANCE_ALPHA:
        case kGL_LUMINANCE8_ALPHA8:
            outFmt = MTLPixelFormatRG8Unorm;
            outSwizzle = MTLTextureSwizzleChannelsMake(
                MTLTextureSwizzleRed, MTLTextureSwizzleRed,
                MTLTextureSwizzleRed, MTLTextureSwizzleGreen);
            return true;
        case kGL_BGRA:
            outFmt = MTLPixelFormatBGRA8Unorm;
            return true;
        case kGL_RGB:
        case kGL_RGB8:
            outFmt = MTLPixelFormatRGBA8Unorm;
            outExpandRGB = (format == kGL_RGB);
            return true;
        case kGL_RGBA:
        case kGL_RGBA8:
        default:
            if (format == kGL_BGRA) {
                outFmt = MTLPixelFormatBGRA8Unorm;
            } else {
                outFmt = MTLPixelFormatRGBA8Unorm;
                if (format == kGL_RGB) outExpandRGB = true;
                if (type == kGL_UNSIGNED_INT_8_8_8_8) {
                    outSwizzle = MTLTextureSwizzleChannelsMake(
                        MTLTextureSwizzleAlpha, MTLTextureSwizzleBlue,
                        MTLTextureSwizzleGreen, MTLTextureSwizzleRed);
                }
            }
            if (type == kGL_HALF_FLOAT) outFmt = MTLPixelFormatRGBA16Float;
            return true;
    }
}

static bool SwizzleIsIdentity(const MTLTextureSwizzleChannels& s) {
    return s.red == MTLTextureSwizzleRed &&
           s.green == MTLTextureSwizzleGreen &&
           s.blue == MTLTextureSwizzleBlue &&
           s.alpha == MTLTextureSwizzleAlpha;
}

static id<MTLSamplerState> GetOrCreateSampler(const TextureObj& tex) {
    auto& ctx = GetMetalContext();
    bool hasMipFilter = (tex.minFilter == kGL_NEAREST_MIPMAP_NEAREST ||
                         tex.minFilter == kGL_LINEAR_MIPMAP_NEAREST ||
                         tex.minFilter == kGL_NEAREST_MIPMAP_LINEAR ||
                         tex.minFilter == kGL_LINEAR_MIPMAP_LINEAR);
    uint64_t key = 0;
    key = HashCombine(key, tex.wrapS);
    key = HashCombine(key, tex.wrapT);
    key = HashCombine(key, tex.minFilter);
    key = HashCombine(key, tex.magFilter);
    key = HashCombine(key, (uint64_t)(tex.maxAnisotropy > 1.0f ? (int)tex.maxAnisotropy : 1));
    key = HashCombine(key, hasMipFilter ? 1ULL : 0ULL);

    auto it = ctx.samplerCache.find(key);
    if (it != ctx.samplerCache.end()) return it->second;

    MTLSamplerDescriptor* sd = [[MTLSamplerDescriptor alloc] init];
    sd.sAddressMode = ToMTLAddressMode(tex.wrapS);
    sd.tAddressMode = ToMTLAddressMode(tex.wrapT);
    sd.magFilter = (tex.magFilter == kGL_NEAREST) ? MTLSamplerMinMagFilterNearest : MTLSamplerMinMagFilterLinear;

    switch (tex.minFilter) {
        case kGL_NEAREST:
            sd.minFilter = MTLSamplerMinMagFilterNearest;
            sd.mipFilter = MTLSamplerMipFilterNotMipmapped;
            break;
        case kGL_LINEAR:
            sd.minFilter = MTLSamplerMinMagFilterLinear;
            sd.mipFilter = MTLSamplerMipFilterNotMipmapped;
            break;
        case kGL_NEAREST_MIPMAP_NEAREST:
            sd.minFilter = MTLSamplerMinMagFilterNearest;
            sd.mipFilter = MTLSamplerMipFilterNearest;
            break;
        case kGL_LINEAR_MIPMAP_NEAREST:
            sd.minFilter = MTLSamplerMinMagFilterLinear;
            sd.mipFilter = MTLSamplerMipFilterNearest;
            break;
        case kGL_NEAREST_MIPMAP_LINEAR:
            sd.minFilter = MTLSamplerMinMagFilterNearest;
            sd.mipFilter = MTLSamplerMipFilterLinear;
            break;
        case kGL_LINEAR_MIPMAP_LINEAR:
        default:
            sd.minFilter = MTLSamplerMinMagFilterLinear;
            sd.mipFilter = MTLSamplerMipFilterLinear;
            break;
    }
    sd.maxAnisotropy = std::max(1, std::min(16, (int)tex.maxAnisotropy));
    id<MTLSamplerState> s = [ctx.device newSamplerStateWithDescriptor:sd];
    ctx.samplerCache[key] = s;
    return s;
}

static MTLStencilOperation ToMTLStencilOp(uint32_t op) {
    switch (op) {
        case kGL_ZERO:      return MTLStencilOperationZero;
        case kGL_REPLACE:   return MTLStencilOperationReplace;
        case kGL_INCR:      return MTLStencilOperationIncrementClamp;
        case kGL_DECR:      return MTLStencilOperationDecrementClamp;
        case kGL_INVERT:    return MTLStencilOperationInvert;
        case kGL_INCR_WRAP: return MTLStencilOperationIncrementWrap;
        case kGL_DECR_WRAP: return MTLStencilOperationDecrementWrap;
        case kGL_KEEP:
        default:            return MTLStencilOperationKeep;
    }
}

static id<MTLDepthStencilState> GetOrCreateDepthStencil(bool hasDepth, bool hasStencil) {
    auto& ctx = GetMetalContext();
    bool effDepthTest = hasDepth && ctx.depthTestEnabled;
    bool effDepthWrite = hasDepth && ctx.depthTestEnabled && ctx.depthWriteEnabled;
    bool effStencilTest = hasStencil && ctx.stencilTestEnabled;

    uint64_t key = 0;
    key = HashCombine(key, effDepthTest ? 1ULL : 0ULL);
    key = HashCombine(key, effDepthWrite ? 1ULL : 0ULL);
    key = HashCombine(key, effDepthTest ? ctx.depthFunc : kGL_ALWAYS);
    key = HashCombine(key, effStencilTest ? 1ULL : 0ULL);
    if (effStencilTest) {
        key = HashCombine(key, ctx.stencilFunc);
        key = HashCombine(key, ctx.stencilValueMask);
        key = HashCombine(key, ctx.stencilWriteMask);
        key = HashCombine(key, ctx.stencilFailOp);
        key = HashCombine(key, ctx.stencilZFailOp);
        key = HashCombine(key, ctx.stencilZPassOp);
    }
    auto it = ctx.depthStencilCache.find(key);
    if (it != ctx.depthStencilCache.end()) return it->second;

    MTLDepthStencilDescriptor* ds = [[MTLDepthStencilDescriptor alloc] init];
    ds.depthCompareFunction = effDepthTest ? ToMTLCompare(ctx.depthFunc) : MTLCompareFunctionAlways;
    ds.depthWriteEnabled = effDepthWrite ? YES : NO;
    if (effStencilTest) {
        MTLStencilDescriptor* sd = [[MTLStencilDescriptor alloc] init];
        sd.stencilCompareFunction = ToMTLCompare(ctx.stencilFunc);
        sd.stencilFailureOperation = ToMTLStencilOp(ctx.stencilFailOp);
        sd.depthFailureOperation = ToMTLStencilOp(ctx.stencilZFailOp);
        sd.depthStencilPassOperation = ToMTLStencilOp(ctx.stencilZPassOp);
        sd.readMask = (uint32_t)(ctx.stencilValueMask & 0xFFu);
        sd.writeMask = (uint32_t)(ctx.stencilWriteMask & 0xFFu);
        ds.frontFaceStencil = sd;
        ds.backFaceStencil = sd;
    }
    id<MTLDepthStencilState> state = [ctx.device newDepthStencilStateWithDescriptor:ds];
    ctx.depthStencilCache[key] = state;
    return state;
}

// ============================================================================
// GL API implementations
// ============================================================================

extern "C" {

static const uint8_t* mgl_glGetString(uint32_t name) {
    auto& ctx = GetMetalContext();
    switch (name) {
        case kGL_VENDOR: return (const uint8_t*)"Apple (Shank1Metal)";
        case kGL_RENDERER: {
            static std::string rendererStr;
            if (rendererStr.empty() && ctx.device) {
                rendererStr = std::string([ctx.device.name UTF8String]) + " (Metal)";
            }
            return (const uint8_t*)(rendererStr.empty() ? "Apple Metal GPU" : rendererStr.c_str());
        }
        case kGL_VERSION: return (const uint8_t*)"2.1 Metal";
        case kGL_SHADING_LANGUAGE_VERSION: return (const uint8_t*)"1.20";
        case kGL_EXTENSIONS: {
            static std::string extStr;
            if (extStr.empty()) {
                for (size_t i = 0; i < sizeof(kExtensionsList) / sizeof(kExtensionsList[0]); i++) {
                    if (i > 0) extStr += " ";
                    extStr += kExtensionsList[i];
                }
            }
            return (const uint8_t*)extStr.c_str();
        }
        default: return (const uint8_t*)"";
    }
}

static const uint8_t* mgl_glGetStringi(uint32_t name, uint32_t index) {
    if (name == kGL_EXTENSIONS) {
        size_t count = sizeof(kExtensionsList) / sizeof(kExtensionsList[0]);
        if (index < count) return (const uint8_t*)kExtensionsList[index];
    }
    return nullptr;
}

static uint32_t mgl_glGetError(void) {
    auto& ctx = GetMetalContext();
    uint32_t err = ctx.lastError;
    ctx.lastError = kGL_NO_ERROR;
    return err;
}

static void mgl_glGetIntegerv(uint32_t pname, int32_t* params) {
    if (!params) return;
    auto& ctx = GetMetalContext();
    switch (pname) {
        case kGL_MAX_TEXTURE_IMAGE_UNITS:
        case kGL_MAX_COMBINED_TEXTURE_IMAGE_UNITS:
        case kGL_MAX_VERTEX_TEXTURE_IMAGE_UNITS:
            *params = kMaxTextureUnits;
            break;
        case kGL_MAX_VERTEX_ATTRIBS:
            *params = kMaxVertexAttribs;
            break;
        case kGL_MAX_VERTEX_UNIFORM_COMPONENTS:
        case kGL_MAX_FRAGMENT_UNIFORM_COMPONENTS:
            *params = 4096;
            break;
        case kGL_MAX_TEXTURE_SIZE:
            *params = 8192;
            break;
        case kGL_MAX_DRAW_BUFFERS:
        case kGL_MAX_COLOR_ATTACHMENTS_EXT:
            *params = kMaxColorAttachments;
            break;
        case kGL_NUM_EXTENSIONS:
            *params = (int32_t)(sizeof(kExtensionsList) / sizeof(kExtensionsList[0]));
            break;
        case kGL_VIEWPORT:
            params[0] = ctx.viewportX;
            params[1] = ctx.viewportY;
            params[2] = ctx.viewportW;
            params[3] = ctx.viewportH;
            break;
        case kGL_FRAMEBUFFER_BINDING_EXT:
            *params = (int32_t)ctx.boundDrawFbo;
            break;
        case kGL_READ_FRAMEBUFFER_BINDING_EXT:
            *params = (int32_t)ctx.boundReadFbo;
            break;
        case kGL_ARRAY_BUFFER_BINDING:
            *params = (int32_t)ctx.boundArrayBuffer;
            break;
        case kGL_ELEMENT_ARRAY_BUFFER_BINDING:
            *params = (int32_t)ctx.boundElementArrayBuffer;
            break;
        case kGL_STENCIL_BITS:
            *params = 8;
            break;
        default:
            *params = 0;
            break;
    }
}

static void mgl_glViewport(int32_t x, int32_t y, int32_t width, int32_t height) {
    auto& ctx = GetMetalContext();
    ctx.viewportX = x;
    ctx.viewportY = y;
    ctx.viewportW = width;
    ctx.viewportH = height;
}

static void mgl_glScissor(int32_t x, int32_t y, int32_t width, int32_t height) {
    auto& ctx = GetMetalContext();
    ctx.scissorX = x;
    ctx.scissorY = y;
    ctx.scissorW = width;
    ctx.scissorH = height;
}

static void mgl_glEnable(uint32_t cap) {
    auto& ctx = GetMetalContext();
    switch (cap) {
        case kGL_BLEND: ctx.blendEnabled = true; break;
        case kGL_DEPTH_TEST: ctx.depthTestEnabled = true; break;
        case kGL_STENCIL_TEST: ctx.stencilTestEnabled = true; break;
        case kGL_ALPHA_TEST: ctx.alphaTestEnabled = true; break;
        case kGL_SCISSOR_TEST: ctx.scissorEnabled = true; break;
        case kGL_CULL_FACE: ctx.cullFaceEnabled = true; break;
        default: break;
    }
}

static void mgl_glDisable(uint32_t cap) {
    auto& ctx = GetMetalContext();
    switch (cap) {
        case kGL_BLEND: ctx.blendEnabled = false; break;
        case kGL_DEPTH_TEST: ctx.depthTestEnabled = false; break;
        case kGL_STENCIL_TEST: ctx.stencilTestEnabled = false; break;
        case kGL_ALPHA_TEST: ctx.alphaTestEnabled = false; break;
        case kGL_SCISSOR_TEST: ctx.scissorEnabled = false; break;
        case kGL_CULL_FACE: ctx.cullFaceEnabled = false; break;
        default: break;
    }
}

static void mgl_glClearColor(float r, float g, float b, float a) {
    auto& ctx = GetMetalContext();
    ctx.clearColor[0] = r;
    ctx.clearColor[1] = g;
    ctx.clearColor[2] = b;
    ctx.clearColor[3] = a;
}

static void mgl_glClearDepth(double d) {
    GetMetalContext().clearDepth = d;
}

static void mgl_glClearStencil(int32_t s) {
    GetMetalContext().clearStencil = s;
}

static void mgl_glClear(uint32_t mask) {
    if (mask == 0) return;
    EnsureRenderEncoder(true, mask);
}

static void mgl_glAlphaFunc(uint32_t func, float ref) {
    auto& ctx = GetMetalContext();
    ctx.alphaTestFunc = func;
    ctx.alphaTestRef = ref;
}

static void mgl_glBlendFunc(uint32_t sfactor, uint32_t dfactor) {
    auto& ctx = GetMetalContext();
    ctx.blendSrcRGB = ctx.blendSrcA = sfactor;
    ctx.blendDstRGB = ctx.blendDstA = dfactor;
}

static void mgl_glBlendFuncSeparate(uint32_t srcRGB, uint32_t dstRGB, uint32_t srcA, uint32_t dstA) {
    auto& ctx = GetMetalContext();
    ctx.blendSrcRGB = srcRGB;
    ctx.blendDstRGB = dstRGB;
    ctx.blendSrcA = srcA;
    ctx.blendDstA = dstA;
}

static void mgl_glBlendEquation(uint32_t mode) {
    auto& ctx = GetMetalContext();
    ctx.blendEqRGB = ctx.blendEqA = mode;
}

static void mgl_glBlendEquationSeparate(uint32_t modeRGB, uint32_t modeA) {
    auto& ctx = GetMetalContext();
    ctx.blendEqRGB = modeRGB;
    ctx.blendEqA = modeA;
}

static void mgl_glDepthFunc(uint32_t func) {
    GetMetalContext().depthFunc = func;
}

static void mgl_glDepthMask(uint8_t flag) {
    GetMetalContext().depthWriteEnabled = (flag != 0);
}

static void mgl_glDepthRange(double nearVal, double farVal) {
    auto& ctx = GetMetalContext();
    ctx.depthRangeNear = nearVal;
    ctx.depthRangeFar = farVal;
}

static void mgl_glStencilFunc(uint32_t func, int32_t ref, uint32_t mask) {
    auto& ctx = GetMetalContext();
    ctx.stencilFunc = func;
    ctx.stencilRef = ref;
    ctx.stencilValueMask = mask;
}

static void mgl_glStencilMask(uint32_t mask) {
    GetMetalContext().stencilWriteMask = mask;
}

static void mgl_glStencilOp(uint32_t sfail, uint32_t dpfail, uint32_t dppass) {
    auto& ctx = GetMetalContext();
    ctx.stencilFailOp = sfail;
    ctx.stencilZFailOp = dpfail;
    ctx.stencilZPassOp = dppass;
}

static void mgl_glClientActiveTexture(uint32_t texture) {
    uint32_t unit = (texture >= kGL_TEXTURE0) ? (texture - kGL_TEXTURE0) : texture;
    if (unit < kMaxTextureUnits) GetMetalContext().clientActiveTextureUnit = unit;
}

static void mgl_glVertexAttrib4f(uint32_t index, float x, float y, float z, float w) {
    if (index < kMaxVertexAttribs) {
        auto& d = GetMetalContext().defaultVertexAttribs[index];
        d[0] = x; d[1] = y; d[2] = z; d[3] = w;
    }
}

static void mgl_glMultiTexCoord4fv(uint32_t target, const float* v) {
    (void)target;
    (void)v;
}

static void mgl_glColorMask(uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    auto& ctx = GetMetalContext();
    ctx.colorMask[0] = (r != 0);
    ctx.colorMask[1] = (g != 0);
    ctx.colorMask[2] = (b != 0);
    ctx.colorMask[3] = (a != 0);
}

static void mgl_glCullFace(uint32_t mode) {
    GetMetalContext().cullFaceMode = mode;
}

static void mgl_glFrontFace(uint32_t mode) {
    GetMetalContext().frontFace = mode;
}

static void mgl_glTexEnvf(uint32_t, uint32_t, float) {}
static void mgl_glPixelStorei(uint32_t pname, int32_t param) {
    auto& ctx = GetMetalContext();
    switch (pname) {
        case kGL_UNPACK_ALIGNMENT:
            if (param == 1 || param == 2 || param == 4 || param == 8) {
                ctx.unpackAlignment = static_cast<uint32_t>(param);
            }
            break;
        case kGL_UNPACK_ROW_LENGTH:
            ctx.unpackRowLength = (param > 0) ? static_cast<uint32_t>(param) : 0u;
            break;
        case kGL_UNPACK_SKIP_ROWS:
            ctx.unpackSkipRows = (param > 0) ? static_cast<uint32_t>(param) : 0u;
            break;
        case kGL_UNPACK_SKIP_PIXELS:
            ctx.unpackSkipPixels = (param > 0) ? static_cast<uint32_t>(param) : 0u;
            break;
        default:
            break;
    }
}
static void mgl_glFlush(void) {}
static void mgl_glFinish(void) {
    auto& ctx = GetMetalContext();
    EndCurrentEncoder();
    if (ctx.currentCmdBuf) {
        id<MTLCommandBuffer> cb = ctx.currentCmdBuf;
        [cb commit];
        [cb waitUntilCompleted];
        ctx.currentCmdBuf = nil;
        ctx.ringIndex = (ctx.ringIndex + 1) % kMaxFramesInFlight;
        ctx.ringOffset = 0;
    }
}

// ============================================================================
// Textures
// ============================================================================

static void mgl_glGenTextures(int32_t n, uint32_t* textures) {
    if (!textures || n <= 0) return;
    auto& ctx = GetMetalContext();
    for (int32_t i = 0; i < n; i++) {
        uint32_t id = ctx.nextId++;
        TextureObj obj;
        obj.glId = id;
        ctx.textures[id] = std::move(obj);
        textures[i] = id;
    }
}

static void mgl_glDeleteTextures(int32_t n, const uint32_t* textures) {
    if (!textures || n <= 0) return;
    auto& ctx = GetMetalContext();
    for (int32_t i = 0; i < n; i++) {
        uint32_t id = textures[i];
        if (id == 0) continue;
        for (uint32_t u = 0; u < kMaxTextureUnits; u++) {
            if (ctx.boundTextures2D[u] == id) ctx.boundTextures2D[u] = 0;
        }
        ctx.textures.erase(id);
    }
}

static void mgl_glActiveTexture(uint32_t texture) {
    auto& ctx = GetMetalContext();
    uint32_t unit = texture - kGL_TEXTURE0;
    if (unit < kMaxTextureUnits) ctx.activeTextureUnit = unit;
}

static void mgl_glBindTexture(uint32_t target, uint32_t texture) {
    if (target != kGL_TEXTURE_2D) return;
    auto& ctx = GetMetalContext();
    ctx.boundTextures2D[ctx.activeTextureUnit] = texture;
    if (texture != 0 && ctx.textures.find(texture) == ctx.textures.end()) {
        TextureObj obj;
        obj.glId = texture;
        ctx.textures[texture] = std::move(obj);
    }
}

static void mgl_glTexParameteri(uint32_t target, uint32_t pname, int32_t param) {
    if (target != kGL_TEXTURE_2D) return;
    auto& ctx = GetMetalContext();
    uint32_t id = ctx.boundTextures2D[ctx.activeTextureUnit];
    auto it = ctx.textures.find(id);
    if (it == ctx.textures.end()) return;
    switch (pname) {
        case kGL_TEXTURE_WRAP_S: it->second.wrapS = (uint32_t)param; break;
        case kGL_TEXTURE_WRAP_T: it->second.wrapT = (uint32_t)param; break;
        case kGL_TEXTURE_MIN_FILTER: it->second.minFilter = (uint32_t)param; break;
        case kGL_TEXTURE_MAG_FILTER: it->second.magFilter = (uint32_t)param; break;
        case kGL_TEXTURE_MAX_ANISOTROPY_EXT: it->second.maxAnisotropy = (float)param; break;
        default: break;
    }
}

static void EnsureTextureAllocated(TextureObj& tex, uint32_t w, uint32_t h, uint32_t level,
                                   MTLPixelFormat fmt, bool isComp, bool isDepth, bool hasStencil,
                                   const MTLTextureSwizzleChannels& swizzle) {
    auto& ctx = GetMetalContext();
    uint32_t reqMips = (level > 0) ? (uint32_t)(std::floor(std::log2((double)std::max(w, h))) + 1.0) : 1;
    bool needAlloc = (!tex.mtlTexture);
    if (level == 0 && tex.mtlTexture) {
        if (tex.width != w || tex.height != h || tex.mtlFormat != fmt) {
            needAlloc = true;
        }
    } else if (level > 0 && tex.mtlTexture && level >= tex.mtlTexture.mipmapLevelCount) {
        // Recreate with full mipmap chain and preserve existing mips
        uint32_t fullMips = (uint32_t)(std::floor(std::log2((double)std::max(tex.width, tex.height))) + 1.0);
        MTLTextureDescriptor* td = [MTLTextureDescriptor
            texture2DDescriptorWithPixelFormat:tex.mtlFormat
                                         width:tex.width
                                        height:tex.height
                                     mipmapped:(fullMips > 1)];
        td.mipmapLevelCount = fullMips;
        td.storageMode = MTLStorageModeShared;
        td.usage = tex.isCompressed ? MTLTextureUsageShaderRead
                                    : (MTLTextureUsageShaderRead | MTLTextureUsageRenderTarget);
        id<MTLTexture> newTex = [ctx.device newTextureWithDescriptor:td];
        EndCurrentEncoder();
        EnsureCommandBuffer();
        id<MTLBlitCommandEncoder> blit = [ctx.currentCmdBuf blitCommandEncoder];
        uint32_t copyMips = (uint32_t)std::min(tex.mtlTexture.mipmapLevelCount, newTex.mipmapLevelCount);
        for (uint32_t m = 0; m < copyMips; m++) {
            uint32_t mw = std::max(1u, tex.width >> m);
            uint32_t mh = std::max(1u, tex.height >> m);
            [blit copyFromTexture:tex.mtlTexture
                      sourceSlice:0
                      sourceLevel:m
                     sourceOrigin:MTLOriginMake(0, 0, 0)
                       sourceSize:MTLSizeMake(mw, mh, 1)
                        toTexture:newTex
                 destinationSlice:0
                 destinationLevel:m
                destinationOrigin:MTLOriginMake(0, 0, 0)];
        }
        [blit endEncoding];
        tex.mtlTexture = newTex;
        tex.mipLevels = fullMips;
        tex.mtlView = SwizzleIsIdentity(tex.swizzle)
                          ? tex.mtlTexture
                          : [tex.mtlTexture newTextureViewWithPixelFormat:tex.mtlFormat
                                                              textureType:MTLTextureType2D
                                                                   levels:NSMakeRange(0, fullMips)
                                                                   slices:NSMakeRange(0, 1)
                                                                  swizzle:tex.swizzle];
        return;
    }

    if (needAlloc && w > 0 && h > 0) {
        tex.width = w;
        tex.height = h;
        tex.mtlFormat = fmt;
        tex.isCompressed = isComp;
        tex.isDepth = isDepth;
        tex.hasStencil = hasStencil;
        tex.swizzle = swizzle;
        tex.mipLevels = std::max(1u, reqMips);

        MTLTextureDescriptor* td = [MTLTextureDescriptor
            texture2DDescriptorWithPixelFormat:fmt
                                         width:w
                                        height:h
                                     mipmapped:(tex.mipLevels > 1)];
        td.mipmapLevelCount = tex.mipLevels;
        if (isDepth) {
            td.storageMode = MTLStorageModePrivate;
            td.usage = MTLTextureUsageShaderRead | MTLTextureUsageRenderTarget;
        } else if (isComp) {
            td.storageMode = MTLStorageModeShared;
            td.usage = MTLTextureUsageShaderRead;
        } else {
            td.storageMode = MTLStorageModeShared;
            td.usage = MTLTextureUsageShaderRead | MTLTextureUsageRenderTarget;
        }
        tex.mtlTexture = [ctx.device newTextureWithDescriptor:td];
        tex.mtlView = SwizzleIsIdentity(swizzle)
                          ? tex.mtlTexture
                          : [tex.mtlTexture newTextureViewWithPixelFormat:fmt
                                                              textureType:MTLTextureType2D
                                                                   levels:NSMakeRange(0, tex.mipLevels)
                                                                   slices:NSMakeRange(0, 1)
                                                                  swizzle:swizzle];
    }
}

static uint32_t CalcBytesPerRow(uint32_t w, MTLPixelFormat fmt, bool expandRGB) {
    if (expandRGB) return w * 4;
    switch (fmt) {
        case MTLPixelFormatR8Unorm: return w * 1;
        case MTLPixelFormatRG8Unorm: return w * 2;
        case MTLPixelFormatRGBA8Unorm:
        case MTLPixelFormatBGRA8Unorm: return w * 4;
        case MTLPixelFormatRGBA16Float: return w * 8;
        case MTLPixelFormatBC1_RGBA: return ((std::max(1u, w) + 3) / 4) * 8;
        case MTLPixelFormatBC2_RGBA:
        case MTLPixelFormatBC3_RGBA: return ((std::max(1u, w) + 3) / 4) * 16;
        default: return w * 4;
    }
}

static uint32_t CalcSourceComponents(uint32_t format) {
    switch (format) {
        case kGL_ALPHA:
        case kGL_LUMINANCE:
        case kGL_RED:
            return 1;
        case kGL_LUMINANCE_ALPHA:
        case kGL_RG:
            return 2;
        case kGL_RGB:
            return 3;
        case kGL_RGBA:
        case kGL_BGRA:
        default:
            return 4;
    }
}

static uint32_t CalcTypeBytes(uint32_t type) {
    switch (type) {
        case kGL_HALF_FLOAT:
        case kGL_UNSIGNED_SHORT:
            return 2;
        case kGL_FLOAT:
            return 4;
        default:
            return 1;
    }
}

static void UploadTextureSubRect(TextureObj& tex, uint32_t level, uint32_t x, uint32_t y,
                                 uint32_t w, uint32_t h, uint32_t format, uint32_t type,
                                 const void* pixels, bool expandRGB) {
    if (!pixels || !tex.mtlTexture || w == 0 || h == 0) return;
    if (tex.isDepth) return; // Depth textures are render targets

    auto& ctx = GetMetalContext();
    uint32_t srcBpp = CalcSourceComponents(format) * CalcTypeBytes(type);
    uint32_t rowPixels = (ctx.unpackRowLength > 0) ? ctx.unpackRowLength : w;
    uint32_t rawRowBytes = rowPixels * srcBpp;
    uint32_t align = std::max(1u, ctx.unpackAlignment);
    uint32_t srcRowBytes = (rawRowBytes + align - 1u) & ~(align - 1u);
    const uint8_t* srcBase = static_cast<const uint8_t*>(pixels) +
                             static_cast<size_t>(ctx.unpackSkipRows) * srcRowBytes +
                             static_cast<size_t>(ctx.unpackSkipPixels) * srcBpp;

    if (expandRGB) {
        std::vector<uint8_t> rgba(static_cast<size_t>(w) * h * 4u);
        for (uint32_t row = 0; row < h; row++) {
            const uint8_t* srow = srcBase + static_cast<size_t>(row) * srcRowBytes;
            uint8_t* drow = rgba.data() + static_cast<size_t>(row) * w * 4u;
            for (uint32_t col = 0; col < w; col++) {
                drow[col * 4 + 0] = srow[col * 3 + 0];
                drow[col * 4 + 1] = srow[col * 3 + 1];
                drow[col * 4 + 2] = srow[col * 3 + 2];
                drow[col * 4 + 3] = 255;
            }
        }
        [tex.mtlTexture replaceRegion:MTLRegionMake2D(x, y, w, h)
                          mipmapLevel:level
                            withBytes:rgba.data()
                          bytesPerRow:w * 4];
        return;
    }

    uint32_t dstRowBytes = CalcBytesPerRow(w, tex.mtlFormat, false);
    if (srcRowBytes == dstRowBytes) {
        [tex.mtlTexture replaceRegion:MTLRegionMake2D(x, y, w, h)
                          mipmapLevel:level
                            withBytes:srcBase
                          bytesPerRow:dstRowBytes];
    } else {
        std::vector<uint8_t> packed(static_cast<size_t>(dstRowBytes) * h);
        uint32_t copyBytes = std::min(dstRowBytes, srcRowBytes);
        for (uint32_t row = 0; row < h; row++) {
            std::memcpy(packed.data() + static_cast<size_t>(row) * dstRowBytes,
                        srcBase + static_cast<size_t>(row) * srcRowBytes,
                        copyBytes);
        }
        [tex.mtlTexture replaceRegion:MTLRegionMake2D(x, y, w, h)
                          mipmapLevel:level
                            withBytes:packed.data()
                          bytesPerRow:dstRowBytes];
    }
}

static void mgl_glTexImage2D(uint32_t target, int32_t level, int32_t internalFormat,
                             int32_t width, int32_t height, int32_t border,
                             uint32_t format, uint32_t type, const void* pixels) {
    if (target != kGL_TEXTURE_2D || width <= 0 || height <= 0 || level < 0) return;
    auto& ctx = GetMetalContext();
    uint32_t id = ctx.boundTextures2D[ctx.activeTextureUnit];
    auto it = ctx.textures.find(id);
    if (it == ctx.textures.end()) return;

    MTLPixelFormat fmt;
    bool isComp, isDepth, hasStencil, expandRGB;
    MTLTextureSwizzleChannels swizzle;
    MapGLTextureFormat((uint32_t)internalFormat, format, type, fmt, isComp, isDepth, hasStencil, swizzle, expandRGB);

    EnsureTextureAllocated(it->second, (uint32_t)width, (uint32_t)height, (uint32_t)level,
                           fmt, isComp, isDepth, hasStencil, swizzle);
    if (pixels) {
        UploadTextureSubRect(it->second, (uint32_t)level, 0, 0, (uint32_t)width, (uint32_t)height,
                             format, type, pixels, expandRGB);
    }
}

static void mgl_glTexSubImage2D(uint32_t target, int32_t level, int32_t xoffset, int32_t yoffset,
                                int32_t width, int32_t height, uint32_t format, uint32_t type,
                                const void* pixels) {
    if (target != kGL_TEXTURE_2D || !pixels || width <= 0 || height <= 0 || level < 0) return;
    auto& ctx = GetMetalContext();
    uint32_t id = ctx.boundTextures2D[ctx.activeTextureUnit];
    auto it = ctx.textures.find(id);
    if (it == ctx.textures.end()) return;
    bool expandRGB = (format == kGL_RGB);
    UploadTextureSubRect(it->second, (uint32_t)level, (uint32_t)xoffset, (uint32_t)yoffset,
                         (uint32_t)width, (uint32_t)height, format, type, pixels, expandRGB);
}

static void mgl_glCompressedTexImage2D(uint32_t target, int32_t level, uint32_t internalFormat,
                                       int32_t width, int32_t height, int32_t border,
                                       int32_t imageSize, const void* data) {
    if (target != kGL_TEXTURE_2D || width <= 0 || height <= 0 || level < 0) return;
    auto& ctx = GetMetalContext();
    uint32_t id = ctx.boundTextures2D[ctx.activeTextureUnit];
    auto it = ctx.textures.find(id);
    if (it == ctx.textures.end()) return;

    MTLPixelFormat fmt;
    bool isComp, isDepth, hasStencil, expandRGB;
    MTLTextureSwizzleChannels swizzle;
    MapGLTextureFormat(internalFormat, 0, 0, fmt, isComp, isDepth, hasStencil, swizzle, expandRGB);
    EnsureTextureAllocated(it->second, (uint32_t)width, (uint32_t)height, (uint32_t)level,
                           fmt, true, false, false, swizzle);
    if (data && it->second.mtlTexture) {
        [it->second.mtlTexture replaceRegion:MTLRegionMake2D(0, 0, (uint32_t)width, (uint32_t)height)
                                 mipmapLevel:(uint32_t)level
                                   withBytes:data
                                 bytesPerRow:CalcBytesPerRow((uint32_t)width, it->second.mtlFormat, false)];
    }
}

static void mgl_glCompressedTexSubImage2D(uint32_t target, int32_t level, int32_t xoffset, int32_t yoffset,
                                          int32_t width, int32_t height, uint32_t format,
                                          int32_t imageSize, const void* data) {
    if (target != kGL_TEXTURE_2D || !data || width <= 0 || height <= 0 || level < 0) return;
    auto& ctx = GetMetalContext();
    uint32_t id = ctx.boundTextures2D[ctx.activeTextureUnit];
    auto it = ctx.textures.find(id);
    if (it == ctx.textures.end() || !it->second.mtlTexture) return;
    [it->second.mtlTexture replaceRegion:MTLRegionMake2D((uint32_t)xoffset, (uint32_t)yoffset, (uint32_t)width, (uint32_t)height)
                             mipmapLevel:(uint32_t)level
                               withBytes:data
                             bytesPerRow:CalcBytesPerRow((uint32_t)width, it->second.mtlFormat, false)];
}

// ============================================================================
// Buffers
// ============================================================================

static uint32_t* BoundBufferSlot(uint32_t target) {
    auto& ctx = GetMetalContext();
    if (target == kGL_ARRAY_BUFFER) return &ctx.boundArrayBuffer;
    if (target == kGL_ELEMENT_ARRAY_BUFFER) return &ctx.boundElementArrayBuffer;
    return nullptr;
}

static void mgl_glGenBuffers(int32_t n, uint32_t* buffers) {
    if (!buffers || n <= 0) return;
    auto& ctx = GetMetalContext();
    for (int32_t i = 0; i < n; i++) {
        uint32_t id = ctx.nextId++;
        BufferObj b;
        b.glId = id;
        ctx.buffers[id] = std::move(b);
        buffers[i] = id;
    }
}

static void mgl_glDeleteBuffers(int32_t n, const uint32_t* buffers) {
    if (!buffers || n <= 0) return;
    auto& ctx = GetMetalContext();
    for (int32_t i = 0; i < n; i++) {
        uint32_t id = buffers[i];
        if (id == 0) continue;
        if (ctx.boundArrayBuffer == id) ctx.boundArrayBuffer = 0;
        if (ctx.boundElementArrayBuffer == id) ctx.boundElementArrayBuffer = 0;
        ctx.buffers.erase(id);
    }
}

static void mgl_glBindBuffer(uint32_t target, uint32_t buffer) {
    uint32_t* slot = BoundBufferSlot(target);
    if (!slot) return;
    *slot = buffer;
    auto& ctx = GetMetalContext();
    if (buffer != 0 && ctx.buffers.find(buffer) == ctx.buffers.end()) {
        BufferObj b;
        b.glId = buffer;
        ctx.buffers[buffer] = std::move(b);
    }
}

static void mgl_glBufferData(uint32_t target, ptrdiff_t size, const void* data, uint32_t usage) {
    uint32_t* slot = BoundBufferSlot(target);
    if (!slot || *slot == 0 || size < 0) return;
    auto& ctx = GetMetalContext();
    auto& b = ctx.buffers[*slot];
    b.usage = usage;
    b.data.resize((size_t)size);
    if (data && size > 0) {
        std::memcpy(b.data.data(), data, (size_t)size);
    }
    b.staticDirty = true;
    b.uploadCount++;
}

static void mgl_glBufferSubData(uint32_t target, ptrdiff_t offset, ptrdiff_t size, const void* data) {
    uint32_t* slot = BoundBufferSlot(target);
    if (!slot || *slot == 0 || !data || offset < 0 || size <= 0) return;
    auto& ctx = GetMetalContext();
    auto& b = ctx.buffers[*slot];
    if ((size_t)(offset + size) > b.data.size()) {
        b.data.resize((size_t)(offset + size));
    }
    std::memcpy(b.data.data() + offset, data, (size_t)size);
    b.staticDirty = true;
    b.uploadCount++;
}

static void* mgl_glMapBuffer(uint32_t target, uint32_t access) {
    uint32_t* slot = BoundBufferSlot(target);
    if (!slot || *slot == 0) return nullptr;
    auto& b = GetMetalContext().buffers[*slot];
    b.isMapped = true;
    b.mapOffset = 0;
    b.mapLength = (uint32_t)b.data.size();
    return b.data.data();
}

static void* mgl_glMapBufferRange(uint32_t target, ptrdiff_t offset, ptrdiff_t length, uint32_t access) {
    uint32_t* slot = BoundBufferSlot(target);
    if (!slot || *slot == 0 || offset < 0 || length < 0) return nullptr;
    auto& b = GetMetalContext().buffers[*slot];
    if ((size_t)(offset + length) > b.data.size()) {
        b.data.resize((size_t)(offset + length));
    }
    b.isMapped = true;
    b.mapOffset = (uint32_t)offset;
    b.mapLength = (uint32_t)length;
    b.explicitFlush = (access & kGL_MAP_FLUSH_EXPLICIT_BIT) != 0;
    return b.data.data() + offset;
}

static uint8_t mgl_glUnmapBuffer(uint32_t target) {
    uint32_t* slot = BoundBufferSlot(target);
    if (!slot || *slot == 0) return kGL_FALSE;
    auto& b = GetMetalContext().buffers[*slot];
    b.isMapped = false;
    b.staticDirty = true;
    b.uploadCount++;
    return kGL_TRUE;
}

static void mgl_glBufferParameteriAPPLE(uint32_t, uint32_t, int32_t) {}

static void mgl_glFlushMappedBufferRangeAPPLE(uint32_t target, ptrdiff_t, ptrdiff_t) {
    uint32_t* slot = BoundBufferSlot(target);
    if (!slot || *slot == 0) return;
    auto& b = GetMetalContext().buffers[*slot];
    b.staticDirty = true;
    b.uploadCount++;
}

// ============================================================================
// Framebuffers & Renderbuffers
// ============================================================================

static void mgl_glGenFramebuffersEXT(int32_t n, uint32_t* ids) {
    if (!ids || n <= 0) return;
    auto& ctx = GetMetalContext();
    for (int32_t i = 0; i < n; i++) {
        uint32_t id = ctx.nextId++;
        FramebufferObj f;
        f.id = id;
        ctx.fbos[id] = f;
        ids[i] = id;
    }
}

static void mgl_glDeleteFramebuffersEXT(int32_t n, const uint32_t* ids) {
    if (!ids || n <= 0) return;
    auto& ctx = GetMetalContext();
    for (int32_t i = 0; i < n; i++) {
        if (ids[i] == 0) continue;
        if (ctx.boundDrawFbo == ids[i]) ctx.boundDrawFbo = 0;
        if (ctx.boundReadFbo == ids[i]) ctx.boundReadFbo = 0;
        ctx.fbos.erase(ids[i]);
    }
}

static void mgl_glBindFramebufferEXT(uint32_t target, uint32_t fbo) {
    auto& ctx = GetMetalContext();
    if (fbo != 0 && ctx.fbos.find(fbo) == ctx.fbos.end()) {
        FramebufferObj f;
        f.id = fbo;
        ctx.fbos[fbo] = f;
    }
    if (target == kGL_FRAMEBUFFER_EXT) {
        if (ctx.boundDrawFbo != fbo) EndCurrentEncoder();
        ctx.boundDrawFbo = fbo;
        ctx.boundReadFbo = fbo;
    } else if (target == kGL_DRAW_FRAMEBUFFER_EXT) {
        if (ctx.boundDrawFbo != fbo) EndCurrentEncoder();
        ctx.boundDrawFbo = fbo;
    } else if (target == kGL_READ_FRAMEBUFFER_EXT) {
        ctx.boundReadFbo = fbo;
    }
}

static void mgl_glFramebufferTexture2DEXT(uint32_t target, uint32_t attachment,
                                         uint32_t textarget, uint32_t texture, int32_t level) {
    auto& ctx = GetMetalContext();
    uint32_t fboId = (target == kGL_READ_FRAMEBUFFER_EXT) ? ctx.boundReadFbo : ctx.boundDrawFbo;
    if (fboId == 0) return;
    if (fboId == ctx.encoderFboId) EndCurrentEncoder();
    auto& fbo = ctx.fbos[fboId];
    FBOAttachment att{false, texture, (uint32_t)level};
    if (attachment >= kGL_COLOR_ATTACHMENT0_EXT && attachment < kGL_COLOR_ATTACHMENT0_EXT + kMaxColorAttachments) {
        fbo.color[attachment - kGL_COLOR_ATTACHMENT0_EXT] = att;
    } else if (attachment == kGL_DEPTH_ATTACHMENT_EXT) {
        fbo.depth = att;
    } else if (attachment == kGL_STENCIL_ATTACHMENT_EXT) {
        fbo.stencil = att;
    } else if (attachment == kGL_DEPTH_STENCIL_ATTACHMENT) {
        fbo.depth = att;
        fbo.stencil = att;
    }
}

static void mgl_glGenRenderbuffersEXT(int32_t n, uint32_t* ids) {
    if (!ids || n <= 0) return;
    auto& ctx = GetMetalContext();
    for (int32_t i = 0; i < n; i++) {
        uint32_t id = ctx.nextId++;
        RenderbufferObj rb;
        rb.glId = id;
        ctx.renderbuffers[id] = std::move(rb);
        ids[i] = id;
    }
}

static void mgl_glDeleteRenderbuffersEXT(int32_t n, const uint32_t* ids) {
    if (!ids || n <= 0) return;
    auto& ctx = GetMetalContext();
    for (int32_t i = 0; i < n; i++) {
        if (ids[i] == 0) continue;
        if (ctx.boundRenderbuffer == ids[i]) ctx.boundRenderbuffer = 0;
        ctx.renderbuffers.erase(ids[i]);
    }
}

static void mgl_glBindRenderbufferEXT(uint32_t target, uint32_t renderbuffer) {
    if (target != kGL_RENDERBUFFER_EXT) return;
    auto& ctx = GetMetalContext();
    ctx.boundRenderbuffer = renderbuffer;
    if (renderbuffer != 0 && ctx.renderbuffers.find(renderbuffer) == ctx.renderbuffers.end()) {
        RenderbufferObj rb;
        rb.glId = renderbuffer;
        ctx.renderbuffers[renderbuffer] = std::move(rb);
    }
}

static void mgl_glRenderbufferStorageEXT(uint32_t target, uint32_t internalformat, int32_t width, int32_t height) {
    if (target != kGL_RENDERBUFFER_EXT || width <= 0 || height <= 0) return;
    auto& ctx = GetMetalContext();
    if (ctx.boundRenderbuffer == 0) return;
    auto& rb = ctx.renderbuffers[ctx.boundRenderbuffer];
    rb.width = (uint32_t)width;
    rb.height = (uint32_t)height;

    MTLPixelFormat fmt = MTLPixelFormatRGBA8Unorm;
    bool isDepth = false;
    switch (internalformat) {
        case kGL_DEPTH_COMPONENT:
        case kGL_DEPTH_COMPONENT24:
        case kGL_DEPTH_COMPONENT32F:
            fmt = MTLPixelFormatDepth32Float;
            isDepth = true;
            break;
        case kGL_DEPTH_STENCIL:
        case kGL_DEPTH24_STENCIL8:
            fmt = MTLPixelFormatDepth32Float_Stencil8;
            isDepth = true;
            break;
        case kGL_RGBA16F:
            fmt = MTLPixelFormatRGBA16Float;
            break;
        default:
            fmt = MTLPixelFormatRGBA8Unorm;
            break;
    }
    rb.mtlFormat = fmt;
    MTLTextureDescriptor* td = [MTLTextureDescriptor
        texture2DDescriptorWithPixelFormat:fmt
                                     width:rb.width
                                    height:rb.height
                                 mipmapped:NO];
    td.storageMode = MTLStorageModePrivate;
    td.usage = isDepth ? MTLTextureUsageRenderTarget
                       : (MTLTextureUsageShaderRead | MTLTextureUsageRenderTarget);
    rb.mtlTexture = [ctx.device newTextureWithDescriptor:td];
}

static void mgl_glFramebufferRenderbufferEXT(uint32_t target, uint32_t attachment,
                                             uint32_t renderbuffertarget, uint32_t renderbuffer) {
    auto& ctx = GetMetalContext();
    uint32_t fboId = (target == kGL_READ_FRAMEBUFFER_EXT) ? ctx.boundReadFbo : ctx.boundDrawFbo;
    if (fboId == 0) return;
    if (fboId == ctx.encoderFboId) EndCurrentEncoder();
    auto& fbo = ctx.fbos[fboId];
    FBOAttachment att{true, renderbuffer, 0};
    if (attachment >= kGL_COLOR_ATTACHMENT0_EXT && attachment < kGL_COLOR_ATTACHMENT0_EXT + kMaxColorAttachments) {
        fbo.color[attachment - kGL_COLOR_ATTACHMENT0_EXT] = att;
    } else if (attachment == kGL_DEPTH_ATTACHMENT_EXT) {
        fbo.depth = att;
    } else if (attachment == kGL_STENCIL_ATTACHMENT_EXT) {
        fbo.stencil = att;
    } else if (attachment == kGL_DEPTH_STENCIL_ATTACHMENT) {
        fbo.depth = att;
        fbo.stencil = att;
    }
}

static uint32_t mgl_glCheckFramebufferStatusEXT(uint32_t) {
    return kGL_FRAMEBUFFER_COMPLETE_EXT;
}

static void mgl_glDrawBuffer(uint32_t buf) {
    auto& ctx = GetMetalContext();
    if (ctx.boundDrawFbo == 0) {
        ctx.defaultDrawBuffer = buf;
        return;
    }
    auto& fbo = ctx.fbos[ctx.boundDrawFbo];
    fbo.drawBuffers[0] = buf;
    fbo.numDrawBuffers = (buf == 0) ? 0 : 1;
}

static void mgl_glDrawBuffers(int32_t n, const uint32_t* bufs) {
    auto& ctx = GetMetalContext();
    if (ctx.boundDrawFbo == 0 || !bufs || n <= 0) return;
    auto& fbo = ctx.fbos[ctx.boundDrawFbo];
    uint32_t count = std::min<uint32_t>((uint32_t)n, kMaxColorAttachments);
    fbo.numDrawBuffers = count;
    for (uint32_t i = 0; i < count; i++) {
        fbo.drawBuffers[i] = bufs[i];
    }
}

static void mgl_glBlitFramebufferEXT(int32_t srcX0, int32_t srcY0, int32_t srcX1, int32_t srcY1,
                                     int32_t dstX0, int32_t dstY0, int32_t dstX1, int32_t dstY1,
                                     uint32_t mask, uint32_t filter) {
    if (!(mask & kGL_COLOR_BUFFER_BIT)) return;
    auto& ctx = GetMetalContext();
    EndCurrentEncoder();
    EnsureDummyTextureAndBlitPipelines();
    EnsureCommandBuffer();

    @autoreleasepool {
        id<MTLTexture> srcColors[kMaxColorAttachments];
        id<MTLTexture> dstColors[kMaxColorAttachments];
        uint32_t srcColorCount = 0, dstColorCount = 0;
        id<MTLTexture> sD, sS, dD, dS;
        uint32_t sw = 0, sh = 0, dw = 0, dh = 0;
        GetCurrentRTInfo(ctx.boundReadFbo, srcColors, srcColorCount, sD, sS, sw, sh);
        GetCurrentRTInfo(ctx.boundDrawFbo, dstColors, dstColorCount, dD, dS, dw, dh);
        if (srcColorCount == 0 || dstColorCount == 0 || sw == 0 || sh == 0 || dw == 0 || dh == 0) return;

        id<MTLTexture> srcTex = srcColors[0];
        id<MTLTexture> dstTex = dstColors[0];

        bool srcIsDefault = (ctx.boundReadFbo == 0);
        bool dstIsDefault = (ctx.boundDrawFbo == 0);

        float u0 = (float)srcX0 / (float)sw;
        float u1 = (float)srcX1 / (float)sw;
        float vSrcBottom = srcIsDefault ? (1.0f - (float)srcY0 / (float)sh) : ((float)srcY0 / (float)sh);
        float vSrcTop    = srcIsDefault ? (1.0f - (float)srcY1 / (float)sh) : ((float)srcY1 / (float)sh);
        float vTop    = dstIsDefault ? vSrcTop : vSrcBottom;
        float vBottom = dstIsDefault ? vSrcBottom : vSrcTop;
        if (dstY1 < dstY0) std::swap(vTop, vBottom);

        double scaleX = (dstIsDefault && ctx.gameWinW > 0) ? ((double)dw / (double)ctx.gameWinW) : 1.0;
        double scaleY = (dstIsDefault && ctx.gameWinH > 0) ? ((double)dh / (double)ctx.gameWinH) : 1.0;
        double rx0 = std::min(dstX0, dstX1) * scaleX;
        double rx1 = std::max(dstX0, dstX1) * scaleX;
        double ry0 = std::min(dstY0, dstY1) * scaleY;
        double ry1 = std::max(dstY0, dstY1) * scaleY;
        bool fullDst = (rx0 <= 0.5 && ry0 <= 0.5 && rx1 >= (double)dw - 0.5 && ry1 >= (double)dh - 0.5);

        MTLRenderPassDescriptor* rpd = [MTLRenderPassDescriptor renderPassDescriptor];
        rpd.colorAttachments[0].texture = dstTex;
        rpd.colorAttachments[0].loadAction = fullDst ? MTLLoadActionDontCare : MTLLoadActionLoad;
        rpd.colorAttachments[0].storeAction = MTLStoreActionStore;

        id<MTLRenderCommandEncoder> enc = [ctx.currentCmdBuf renderCommandEncoderWithDescriptor:rpd];
        id<MTLRenderPipelineState> pso = ctx.blitPipelineBGRA8;
        if (dstTex.pixelFormat == MTLPixelFormatRGBA8Unorm) pso = ctx.blitPipelineRGBA8;
        else if (dstTex.pixelFormat == MTLPixelFormatRGBA16Float) pso = ctx.blitPipelineRGBA16F;
        [enc setRenderPipelineState:pso];

        double vpY = dstIsDefault ? ((double)dh - ry1) : ry0;
        MTLViewport vp{rx0, vpY, std::max(1.0, rx1 - rx0), std::max(1.0, ry1 - ry0), 0.0, 1.0};
        [enc setViewport:vp];

        bool useLinear = (filter != kGL_NEAREST) ||
                         (std::abs(srcX1 - srcX0) != (int)std::llround(rx1 - rx0)) ||
                         (std::abs(srcY1 - srcY0) != (int)std::llround(ry1 - ry0));
        float srcRect[4] = {u0, vTop, u1, vBottom};
        if (ctx.debugLog) {
            static bool loggedOnce = false;
            if (!loggedOnce) {
                loggedOnce = true;
                fprintf(stderr, "[Shank2Metal] Blit srcFBO=%u(%ux%u) dstFBO=%u(%ux%u) srcRect=(%.2f,%.2f,%.2f,%.2f) vp=(%.0f,%.0f,%.0f,%.0f) linear=%d\n",
                        ctx.boundReadFbo, sw, sh, ctx.boundDrawFbo, dw, dh,
                        srcRect[0], srcRect[1], srcRect[2], srcRect[3],
                        vp.originX, vp.originY, vp.width, vp.height, useLinear ? 1 : 0);
            }
        }
        [enc setVertexBytes:srcRect length:sizeof(srcRect) atIndex:0];
        [enc setFragmentTexture:srcTex atIndex:0];
        [enc setFragmentSamplerState:(useLinear ? ctx.blitSamplerLinear : ctx.blitSamplerNearest)
                             atIndex:0];
        [enc drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4];
        [enc endEncoding];
    }
}

// ============================================================================
// Shaders & Programs (Core GL 2.0 + ARB_shader_objects)
// ============================================================================

static uint32_t mgl_glCreateShader(uint32_t shaderType) {
    auto& ctx = GetMetalContext();
    uint32_t id = ctx.nextId++;
    ShaderObj s;
    s.id = id;
    s.glType = shaderType;
    ctx.shaders[id] = std::move(s);
    return id;
}

static uintptr_t mgl_glCreateShaderObjectARB(uint32_t shaderType) {
    return (uintptr_t)mgl_glCreateShader(shaderType);
}

static void mgl_glShaderSource(uint32_t shader, int32_t count, const char* const* strings, const int32_t* lengths) {
    auto& ctx = GetMetalContext();
    auto it = ctx.shaders.find(shader);
    if (it == ctx.shaders.end() || !strings || count <= 0) return;
    std::string combined;
    for (int32_t i = 0; i < count; i++) {
        if (!strings[i]) continue;
        if (lengths && lengths[i] >= 0) {
            combined.append(strings[i], (size_t)lengths[i]);
        } else {
            combined.append(strings[i]);
        }
    }
    it->second.source = std::move(combined);
}

static void mgl_glShaderSourceARB(uintptr_t shaderObj, int32_t count, const char** strings, const int32_t* lengths) {
    mgl_glShaderSource((uint32_t)(shaderObj & 0xFFFFFFFFu), count, strings, lengths);
}

static void mgl_glCompileShader(uint32_t shader) {
    auto& ctx = GetMetalContext();
    auto it = ctx.shaders.find(shader);
    if (it == ctx.shaders.end()) return;
    it->second.compiled = true;
    it->second.infoLog.clear();
}

static void mgl_glCompileShaderARB(uintptr_t shaderObj) {
    mgl_glCompileShader((uint32_t)(shaderObj & 0xFFFFFFFFu));
}

static void mgl_glGetShaderiv(uint32_t shader, uint32_t pname, int32_t* params) {
    if (!params) return;
    auto& ctx = GetMetalContext();
    auto it = ctx.shaders.find(shader);
    if (it == ctx.shaders.end()) { *params = 0; return; }
    switch (pname) {
        case kGL_COMPILE_STATUS: *params = it->second.compiled ? 1 : 0; break;
        case kGL_INFO_LOG_LENGTH: *params = (int32_t)it->second.infoLog.size() + 1; break;
        default: *params = 0; break;
    }
}

static void mgl_glGetShaderInfoLog(uint32_t shader, int32_t maxLength, int32_t* length, char* infoLog) {
    auto& ctx = GetMetalContext();
    auto it = ctx.shaders.find(shader);
    std::string msg = (it != ctx.shaders.end()) ? it->second.infoLog : "";
    int32_t n = std::min<int32_t>(std::max(0, maxLength - 1), (int32_t)msg.size());
    if (infoLog && maxLength > 0) {
        std::memcpy(infoLog, msg.data(), (size_t)n);
        infoLog[n] = '\0';
    }
    if (length) *length = n;
}

static uint32_t mgl_glCreateProgram(void) {
    auto& ctx = GetMetalContext();
    uint32_t id = ctx.nextId++;
    ProgramObj p;
    p.glId = id;
    ctx.programs[id] = std::move(p);
    return id;
}

static uintptr_t mgl_glCreateProgramObjectARB(void) {
    return (uintptr_t)mgl_glCreateProgram();
}

static void mgl_glAttachShader(uint32_t program, uint32_t shader) {
    auto& ctx = GetMetalContext();
    auto pit = ctx.programs.find(program);
    auto sit = ctx.shaders.find(shader);
    if (pit == ctx.programs.end() || sit == ctx.shaders.end()) return;
    if (sit->second.glType == kGL_VERTEX_SHADER) pit->second.vsShaderId = shader;
    else if (sit->second.glType == kGL_FRAGMENT_SHADER) pit->second.fsShaderId = shader;
}

static void mgl_glAttachObjectARB(uintptr_t containerObj, uintptr_t obj) {
    mgl_glAttachShader((uint32_t)(containerObj & 0xFFFFFFFFu), (uint32_t)(obj & 0xFFFFFFFFu));
}

static void mgl_glBindAttribLocation(uint32_t program, uint32_t index, const char* name) {
    if (!name) return;
    auto& ctx = GetMetalContext();
    auto pit = ctx.programs.find(program);
    if (pit == ctx.programs.end()) return;
    pit->second.preLinkAttribLocations[name] = (int)index;
}

static void mgl_glBindAttribLocationARB(uintptr_t programObj, uint32_t index, const char* name) {
    mgl_glBindAttribLocation((uint32_t)(programObj & 0xFFFFFFFFu), index, name);
}

static void DumpShaderPair(uint32_t progId, const std::string& vs, const std::string& fs, const std::string& msl) {
    char path[256];
    snprintf(path, sizeof(path), "/tmp/shank2_metal_shaders/prog_%u.vert.glsl", progId);
    if (FILE* f = fopen(path, "w")) { fwrite(vs.data(), 1, vs.size(), f); fclose(f); }
    snprintf(path, sizeof(path), "/tmp/shank2_metal_shaders/prog_%u.frag.glsl", progId);
    if (FILE* f = fopen(path, "w")) { fwrite(fs.data(), 1, fs.size(), f); fclose(f); }
    snprintf(path, sizeof(path), "/tmp/shank2_metal_shaders/prog_%u.metal", progId);
    if (FILE* f = fopen(path, "w")) { fwrite(msl.data(), 1, msl.size(), f); fclose(f); }
}

static void mgl_glLinkProgram(uint32_t program) {
    auto& ctx = GetMetalContext();
    auto pit = ctx.programs.find(program);
    if (pit == ctx.programs.end()) return;
    auto& prog = pit->second;

    std::string vsSrc, fsSrc;
    if (auto sit = ctx.shaders.find(prog.vsShaderId); sit != ctx.shaders.end()) vsSrc = sit->second.source;
    if (auto sit = ctx.shaders.find(prog.fsShaderId); sit != ctx.shaders.end()) fsSrc = sit->second.source;

    prog.transpiled = TranspileGLSLProgramToMSL(vsSrc, fsSrc, prog.preLinkAttribLocations);
    if (ctx.dumpShaders) {
        DumpShaderPair(program, vsSrc, fsSrc, prog.transpiled.mslSource);
    }

    if (!prog.transpiled.success) {
        prog.linked = false;
        prog.infoLog = prog.transpiled.errorLog;
        fprintf(stderr, "[Shank2Metal] Transpile failed for program %u: %s\n", program, prog.infoLog.c_str());
        return;
    }

    NSString* nsSrc = [NSString stringWithUTF8String:prog.transpiled.mslSource.c_str()];
    NSError* err = nil;
    prog.mtlLibrary = [ctx.device newLibraryWithSource:nsSrc options:nil error:&err];
    if (!prog.mtlLibrary) {
        prog.linked = false;
        prog.infoLog = err ? [[err localizedDescription] UTF8String] : "Metal library compile failed";
        fprintf(stderr, "[Shank2Metal] Metal compile failed for program %u:\n%s\n", program, prog.infoLog.c_str());
        if (!ctx.dumpShaders) {
            mkdir("/tmp/shank2_metal_shaders", 0755);
            DumpShaderPair(program, vsSrc, fsSrc, prog.transpiled.mslSource);
        }
        return;
    }

    prog.vertexFunc = [prog.mtlLibrary newFunctionWithName:@"vertex_main"];
    prog.fragmentFunc = [prog.mtlLibrary newFunctionWithName:@"fragment_main"];
    prog.vsUniformData.assign(prog.transpiled.vsUniformBufferSize, 0);
    prog.fsUniformData.assign(prog.transpiled.psUniformBufferSize, 0);
    prog.linked = (prog.vertexFunc != nil && prog.fragmentFunc != nil);
    if (ctx.debugLog) {
        fprintf(stderr, "[Shank2Metal] Linked program %u (attrs=%zu, samplers=%zu, vsU=%u, fsU=%u, mrt=%u)\n",
                program, prog.transpiled.attributes.size(), prog.transpiled.samplers.size(),
                prog.transpiled.vsUniformBufferSize, prog.transpiled.psUniformBufferSize,
                prog.transpiled.numColorOutputs);
    }
}

static void mgl_glLinkProgramARB(uintptr_t programObj) {
    mgl_glLinkProgram((uint32_t)(programObj & 0xFFFFFFFFu));
}

static void mgl_glGetProgramiv(uint32_t program, uint32_t pname, int32_t* params) {
    if (!params) return;
    auto& ctx = GetMetalContext();
    auto pit = ctx.programs.find(program);
    if (pit == ctx.programs.end()) { *params = 0; return; }
    switch (pname) {
        case kGL_LINK_STATUS: *params = pit->second.linked ? 1 : 0; break;
        case kGL_INFO_LOG_LENGTH: *params = (int32_t)pit->second.infoLog.size() + 1; break;
        case kGL_ACTIVE_ATTRIBUTES: *params = (int32_t)pit->second.transpiled.attributes.size(); break;
        case kGL_ACTIVE_UNIFORMS: *params = (int32_t)pit->second.transpiled.uniformLocations.size(); break;
        default: *params = 0; break;
    }
}

static void mgl_glGetProgramInfoLog(uint32_t program, int32_t maxLength, int32_t* length, char* infoLog) {
    auto& ctx = GetMetalContext();
    auto pit = ctx.programs.find(program);
    std::string msg = (pit != ctx.programs.end()) ? pit->second.infoLog : "";
    int32_t n = std::min<int32_t>(std::max(0, maxLength - 1), (int32_t)msg.size());
    if (infoLog && maxLength > 0) {
        std::memcpy(infoLog, msg.data(), (size_t)n);
        infoLog[n] = '\0';
    }
    if (length) *length = n;
}

static void mgl_glGetObjectParameterivARB(uintptr_t obj, uint32_t pname, int32_t* params) {
    uint32_t id = (uint32_t)(obj & 0xFFFFFFFFu);
    auto& ctx = GetMetalContext();
    if (ctx.programs.find(id) != ctx.programs.end()) {
        mgl_glGetProgramiv(id, pname, params);
    } else {
        mgl_glGetShaderiv(id, pname, params);
    }
}

static void mgl_glGetInfoLogARB(uintptr_t obj, int32_t maxLength, int32_t* length, char* infoLog) {
    uint32_t id = (uint32_t)(obj & 0xFFFFFFFFu);
    auto& ctx = GetMetalContext();
    if (ctx.programs.find(id) != ctx.programs.end()) {
        mgl_glGetProgramInfoLog(id, maxLength, length, infoLog);
    } else {
        mgl_glGetShaderInfoLog(id, maxLength, length, infoLog);
    }
}

static void mgl_glUseProgram(uint32_t program) {
    GetMetalContext().currentProgram = program;
}

static void mgl_glUseProgramObjectARB(uintptr_t programObj) {
    mgl_glUseProgram((uint32_t)(programObj & 0xFFFFFFFFu));
}

static void mgl_glDeleteShader(uint32_t shader) {
    if (shader != 0) GetMetalContext().shaders.erase(shader);
}

static void mgl_glDeleteProgram(uint32_t program) {
    auto& ctx = GetMetalContext();
    if (program == 0) return;
    if (ctx.currentProgram == program) ctx.currentProgram = 0;
    ctx.programs.erase(program);
}

static void mgl_glDeleteObjectARB(uintptr_t obj) {
    uint32_t id = (uint32_t)(obj & 0xFFFFFFFFu);
    auto& ctx = GetMetalContext();
    if (ctx.programs.find(id) != ctx.programs.end()) mgl_glDeleteProgram(id);
    else mgl_glDeleteShader(id);
}

static int32_t mgl_glGetAttribLocation(uint32_t program, const char* name) {
    if (!name) return -1;
    auto& ctx = GetMetalContext();
    auto pit = ctx.programs.find(program);
    if (pit == ctx.programs.end()) return -1;
    for (const auto& a : pit->second.transpiled.attributes) {
        if (a.name == name) return a.location;
    }
    return -1;
}

static int32_t mgl_glGetAttribLocationARB(uintptr_t programObj, const char* name) {
    return mgl_glGetAttribLocation((uint32_t)(programObj & 0xFFFFFFFFu), name);
}

static int32_t mgl_glGetUniformLocation(uint32_t program, const char* name) {
    if (!name) return -1;
    auto& ctx = GetMetalContext();
    auto pit = ctx.programs.find(program);
    if (pit == ctx.programs.end()) return -1;
    const auto& map = pit->second.transpiled.uniformNameToLocation;
    auto it = map.find(name);
    if (it != map.end()) return it->second;
    return -1;
}

static int32_t mgl_glGetUniformLocationARB(uintptr_t programObj, const char* name) {
    return mgl_glGetUniformLocation((uint32_t)(programObj & 0xFFFFFFFFu), name);
}

static void WriteUniformInts(ProgramObj& prog, int32_t location, int32_t count, const int32_t* v, int comps) {
    if (location < 0 || !v || count <= 0) return;
    if ((size_t)location >= prog.transpiled.uniformLocations.size()) return;
    const auto& loc = prog.transpiled.uniformLocations[location];
    if (loc.isSampler) {
        if (loc.samplerIndex >= 0 && (size_t)loc.samplerIndex < prog.transpiled.samplers.size()) {
            prog.transpiled.samplers[loc.samplerIndex].boundTextureUnit = v[0];
        }
        return;
    }
    auto writeStage = [&](bool enabled, uint32_t baseOff, uint32_t rem, uint32_t stride, std::vector<uint8_t>& buf) {
        if (!enabled) return;
        uint32_t n = std::min<uint32_t>((uint32_t)count, rem);
        for (uint32_t i = 0; i < n; i++) {
            uint32_t off = baseOff + i * stride;
            size_t bytes = (size_t)comps * sizeof(int32_t);
            if (off + bytes <= buf.size()) {
                std::memcpy(buf.data() + off, v + i * comps, bytes);
            }
        }
    };
    writeStage(loc.hasVS, loc.vsOffset, loc.vsArrayRemaining, loc.vsStride, prog.vsUniformData);
    writeStage(loc.hasPS, loc.psOffset, loc.psArrayRemaining, loc.psStride, prog.fsUniformData);
}

static void WriteUniformFloats(ProgramObj& prog, int32_t location, int32_t count, const float* v, int comps) {
    if (location < 0 || !v || count <= 0) return;
    if ((size_t)location >= prog.transpiled.uniformLocations.size()) return;
    const auto& loc = prog.transpiled.uniformLocations[location];
    if (loc.isSampler) return;
    auto writeStage = [&](bool enabled, uint32_t baseOff, uint32_t rem, uint32_t stride, std::vector<uint8_t>& buf) {
        if (!enabled) return;
        uint32_t n = std::min<uint32_t>((uint32_t)count, rem);
        for (uint32_t i = 0; i < n; i++) {
            uint32_t off = baseOff + i * stride;
            size_t bytes = (size_t)comps * sizeof(float);
            if (off + bytes <= buf.size()) {
                std::memcpy(buf.data() + off, v + i * comps, bytes);
            }
        }
    };
    writeStage(loc.hasVS, loc.vsOffset, loc.vsArrayRemaining, loc.vsStride, prog.vsUniformData);
    writeStage(loc.hasPS, loc.psOffset, loc.psArrayRemaining, loc.psStride, prog.fsUniformData);
}

static void mgl_glUniform1i(int32_t location, int32_t v0) {
    auto& ctx = GetMetalContext();
    auto pit = ctx.programs.find(ctx.currentProgram);
    if (pit != ctx.programs.end()) WriteUniformInts(pit->second, location, 1, &v0, 1);
}

static void mgl_glUniform1iv(int32_t location, int32_t count, const int32_t* value) {
    auto& ctx = GetMetalContext();
    auto pit = ctx.programs.find(ctx.currentProgram);
    if (pit != ctx.programs.end()) WriteUniformInts(pit->second, location, count, value, 1);
}

static void mgl_glUniform4iv(int32_t location, int32_t count, const int32_t* value) {
    auto& ctx = GetMetalContext();
    auto pit = ctx.programs.find(ctx.currentProgram);
    if (pit != ctx.programs.end()) WriteUniformInts(pit->second, location, count, value, 4);
}

static void mgl_glUniform4fv(int32_t location, int32_t count, const float* value) {
    auto& ctx = GetMetalContext();
    auto pit = ctx.programs.find(ctx.currentProgram);
    if (pit != ctx.programs.end()) WriteUniformFloats(pit->second, location, count, value, 4);
}

static void mgl_glUniform4f(int32_t location, float x, float y, float z, float w) {
    float v[4] = {x, y, z, w};
    mgl_glUniform4fv(location, 1, v);
}

static void mgl_glUniform1f(int32_t location, float v0) {
    auto& ctx = GetMetalContext();
    auto pit = ctx.programs.find(ctx.currentProgram);
    if (pit != ctx.programs.end()) WriteUniformFloats(pit->second, location, 1, &v0, 1);
}

static void mgl_glUniform1fv(int32_t location, int32_t count, const float* value) {
    auto& ctx = GetMetalContext();
    auto pit = ctx.programs.find(ctx.currentProgram);
    if (pit != ctx.programs.end()) WriteUniformFloats(pit->second, location, count, value, 1);
}

static void mgl_glUniform2fv(int32_t location, int32_t count, const float* value) {
    auto& ctx = GetMetalContext();
    auto pit = ctx.programs.find(ctx.currentProgram);
    if (pit != ctx.programs.end()) WriteUniformFloats(pit->second, location, count, value, 2);
}

static void mgl_glUniform3fv(int32_t location, int32_t count, const float* value) {
    auto& ctx = GetMetalContext();
    auto pit = ctx.programs.find(ctx.currentProgram);
    if (pit != ctx.programs.end()) WriteUniformFloats(pit->second, location, count, value, 3);
}

// ============================================================================
// Vertex Attributes & Draw
// ============================================================================

static void mgl_glEnableVertexAttribArray(uint32_t index) {
    if (index < kMaxVertexAttribs) GetMetalContext().attribs[index].enabled = true;
}

static void mgl_glDisableVertexAttribArray(uint32_t index) {
    if (index < kMaxVertexAttribs) GetMetalContext().attribs[index].enabled = false;
}

static void mgl_glVertexAttribPointer(uint32_t index, int32_t size, uint32_t type,
                                      uint8_t normalized, int32_t stride, const void* pointer) {
    if (index >= kMaxVertexAttribs) return;
    auto& ctx = GetMetalContext();
    auto& a = ctx.attribs[index];
    a.size = size;
    a.type = type;
    a.normalized = (normalized != 0);
    a.stride = (stride >= 0) ? (uint32_t)stride : 0;
    a.pointer = pointer;
    a.bufferId = ctx.boundArrayBuffer;
}

struct BoundStream {
    uint32_t bufferId = 0;
    const uint8_t* clientBase = nullptr;
    uint32_t vboBaseOffset = 0;
    uint32_t stride = 0;
    uint32_t maxElemEnd = 0;
    int mtlBufferSlot = 0;
};

static bool ResolveBufferObj(BufferObj& b, id<MTLBuffer> __strong& outBuf, uint32_t& outOff) {
    if (b.data.empty()) return false;
    auto& ctx = GetMetalContext();
    if (!b.staticDirty && b.staticMtlBuffer != nil && b.staticMtlBuffer.length >= b.data.size()) {
        outBuf = b.staticMtlBuffer;
        outOff = 0;
        b.lastDrawFrame = ctx.frameCount;
        return true;
    }
    if (b.ringFrame == ctx.frameCount && b.ringGen == b.uploadCount && b.ringBuf != nil) {
        outBuf = b.ringBuf;
        outOff = b.ringOff;
        b.lastDrawFrame = ctx.frameCount;
        return true;
    }
    if (b.staticMtlBuffer != nil && b.staticDirty) {
        b.staticMtlBuffer = nil; // Mutated after initial static draw; move to transient ring
    }
    if (b.staticMtlBuffer == nil && b.uploadCount <= 1) {
        b.staticMtlBuffer = [ctx.device newBufferWithBytes:b.data.data()
                                                   length:b.data.size()
                                                  options:MTLResourceStorageModeShared];
        b.staticDirty = false;
        b.lastDrawFrame = ctx.frameCount;
        outBuf = b.staticMtlBuffer;
        outOff = 0;
        return outBuf != nil;
    }
    uint32_t fromRing = AllocateTransient((uint32_t)b.data.size(), 16, outBuf, outOff);
    std::memcpy((uint8_t*)[outBuf contents] + outOff, b.data.data(), b.data.size());
    b.lastDrawFrame = ctx.frameCount;
    if (fromRing == 1) {
        b.ringFrame = ctx.frameCount;
        b.ringGen = b.uploadCount;
        b.ringBuf = outBuf;
        b.ringOff = outOff;
    }
    return true;
}

static bool PrepareDrawState(ProgramObj& prog,
                             BoundStream streams[kMaxVertexAttribs],
                             uint32_t& outStreamCount,
                             bool& outAllVBO,
                             uint32_t& outRtW,
                             uint32_t& outRtH) {
    auto& ctx = GetMetalContext();
    outStreamCount = 0;
    outAllVBO = true;
    if (!EnsureRenderEncoder(false, 0)) return false;

    id<MTLTexture> rtColors[kMaxColorAttachments];
    uint32_t rtColorCount = 0;
    id<MTLTexture> rtDepth = nil, rtStencil = nil;
    uint32_t rtW = 0, rtH = 0;
    GetCurrentRTInfo(ctx.boundDrawFbo, rtColors, rtColorCount, rtDepth, rtStencil, rtW, rtH);
    if (rtW == 0 || rtH == 0) return false;
    outRtW = rtW;
    outRtH = rtH;

    bool isDefault = (ctx.boundDrawFbo == 0);
    double scaleX = (isDefault && ctx.gameWinW > 0) ? ((double)rtW / (double)ctx.gameWinW) : 1.0;
    double scaleY = (isDefault && ctx.gameWinH > 0) ? ((double)rtH / (double)ctx.gameWinH) : 1.0;
    double vpX = (double)ctx.viewportX * scaleX;
    double vpW = std::max(1.0, (double)ctx.viewportW * scaleX);
    double vpH = std::max(1.0, (double)ctx.viewportH * scaleY);
    double vpY = isDefault ? ((double)rtH - ((double)ctx.viewportY * scaleY + vpH)) : (double)ctx.viewportY;
    MTLViewport vp{vpX, vpY, vpW, vpH, ctx.depthRangeNear, ctx.depthRangeFar};
    if (!ctx.boundViewportValid ||
        ctx.boundViewport.originX != vp.originX || ctx.boundViewport.originY != vp.originY ||
        ctx.boundViewport.width != vp.width || ctx.boundViewport.height != vp.height ||
        ctx.boundViewport.znear != vp.znear || ctx.boundViewport.zfar != vp.zfar) {
        [ctx.currentEncoder setViewport:vp];
        ctx.boundViewport = vp;
        ctx.boundViewportValid = true;
    }

    MTLScissorRect sr{0, 0, rtW, rtH};
    if (ctx.scissorEnabled) {
        int sx = (int)std::llround((double)ctx.scissorX * scaleX);
        int sw = (int)std::llround((double)ctx.scissorW * scaleX);
        int sh = (int)std::llround((double)ctx.scissorH * scaleY);
        int sy = isDefault ? ((int)rtH - ((int)std::llround((double)ctx.scissorY * scaleY) + sh)) : ctx.scissorY;
        int x0 = std::max(0, sx);
        int y0 = std::max(0, sy);
        int x1 = std::min((int)rtW, sx + sw);
        int y1 = std::min((int)rtH, sy + sh);
        if (x1 <= x0 || y1 <= y0) return false;
        sr = MTLScissorRect{(NSUInteger)x0, (NSUInteger)y0, (NSUInteger)(x1 - x0), (NSUInteger)(y1 - y0)};
    }
    if (!ctx.boundScissorValid ||
        ctx.boundScissor.x != sr.x || ctx.boundScissor.y != sr.y ||
        ctx.boundScissor.width != sr.width || ctx.boundScissor.height != sr.height) {
        [ctx.currentEncoder setScissorRect:sr];
        ctx.boundScissor = sr;
        ctx.boundScissorValid = true;
    }

    MTLCullMode cullMode = MTLCullModeNone;
    if (ctx.cullFaceEnabled) {
        bool invertFlip = !isDefault;
        bool ccw = (ctx.frontFace == kGL_CCW) ^ invertFlip;
        MTLWinding winding = ccw ? MTLWindingCounterClockwise : MTLWindingClockwise;
        if (ctx.boundFrontFacing != (uint32_t)winding) {
            [ctx.currentEncoder setFrontFacingWinding:winding];
            ctx.boundFrontFacing = (uint32_t)winding;
        }
        if (ctx.cullFaceMode == kGL_FRONT) cullMode = MTLCullModeFront;
        else if (ctx.cullFaceMode == kGL_BACK) cullMode = MTLCullModeBack;
    }
    if (ctx.boundCullMode != (uint32_t)cullMode) {
        [ctx.currentEncoder setCullMode:cullMode];
        ctx.boundCullMode = (uint32_t)cullMode;
    }

    id<MTLDepthStencilState> dss = GetOrCreateDepthStencil(rtDepth != nil, rtStencil != nil);
    if (ctx.boundDepthStencil != dss) {
        [ctx.currentEncoder setDepthStencilState:dss];
        ctx.boundDepthStencil = dss;
    }
    uint32_t sref = (uint32_t)(ctx.stencilRef & 0xFF);
    if (ctx.boundStencilRef != sref) {
        [ctx.currentEncoder setStencilReferenceValue:sref];
        ctx.boundStencilRef = sref;
    }

    struct LocalAttrDesc {
        int loc;
        int streamIdx;
        MTLVertexFormat vf;
        uint32_t stride;
    };
    LocalAttrDesc attrDescs[kMaxVertexAttribs];
    uint32_t attrDescCount = 0;

    uint64_t psoKey = 0;
    psoKey = HashCombine(psoKey, prog.glId);
    psoKey = HashCombine(psoKey, ctx.blendEnabled ? 1ULL : 0ULL);
    psoKey = HashCombine(psoKey, ctx.blendSrcRGB);
    psoKey = HashCombine(psoKey, ctx.blendDstRGB);
    psoKey = HashCombine(psoKey, ctx.blendEqRGB);
    psoKey = HashCombine(psoKey, ctx.blendSrcA);
    psoKey = HashCombine(psoKey, ctx.blendDstA);
    psoKey = HashCombine(psoKey, ctx.blendEqA);
    psoKey = HashCombine(psoKey, (uint64_t)((ctx.colorMask[0]?1:0)|(ctx.colorMask[1]?2:0)|(ctx.colorMask[2]?4:0)|(ctx.colorMask[3]?8:0)));
    psoKey = HashCombine(psoKey, rtDepth ? (uint64_t)rtDepth.pixelFormat : 0ULL);
    psoKey = HashCombine(psoKey, rtStencil ? (uint64_t)rtStencil.pixelFormat : 0ULL);
    psoKey = HashCombine(psoKey, (uint64_t)rtColorCount);
    for (uint32_t i = 0; i < rtColorCount; i++) {
        psoKey = HashCombine(psoKey, (uint64_t)rtColors[i].pixelFormat);
    }

    for (const auto& ra : prog.transpiled.attributes) {
        int loc = ra.location;
        if (loc < 0 || (uint32_t)loc >= kMaxVertexAttribs) continue;
        const auto& a = ctx.attribs[loc];
        if (!a.enabled) continue;

        uint32_t elemBytes = 0;
        MTLVertexFormat vf = ToMTLVertexFormat(a.type, a.size, a.normalized, elemBytes);
        uint32_t effectiveStride = (a.stride > 0) ? a.stride : elemBytes;

        int streamIdx = (int)outStreamCount;
        BoundStream& bs = streams[outStreamCount++];
        bs.bufferId = a.bufferId;
        bs.stride = effectiveStride;
        bs.maxElemEnd = elemBytes;
        bs.mtlBufferSlot = streamIdx;
        if (a.bufferId == 0) {
            bs.clientBase = (const uint8_t*)a.pointer;
            bs.vboBaseOffset = 0;
            outAllVBO = false;
        } else {
            bs.clientBase = nullptr;
            bs.vboBaseOffset = (uint32_t)(uintptr_t)a.pointer;
        }

        attrDescs[attrDescCount++] = LocalAttrDesc{loc, streamIdx, vf, effectiveStride};

        psoKey = HashCombine(psoKey, (uint64_t)loc);
        psoKey = HashCombine(psoKey, (uint64_t)vf);
        psoKey = HashCombine(psoKey, (uint64_t)effectiveStride);
        psoKey = HashCombine(psoKey, (uint64_t)streamIdx);
    }

    id<MTLRenderPipelineState> pso = nil;
    auto psoIt = ctx.pipelineCache.find(psoKey);
    if (psoIt != ctx.pipelineCache.end()) {
        pso = psoIt->second;
    } else {
        @autoreleasepool {
            MTLVertexDescriptor* vdesc = [MTLVertexDescriptor vertexDescriptor];
            for (uint32_t i = 0; i < attrDescCount; i++) {
                const auto& ad = attrDescs[i];
                vdesc.attributes[ad.loc].format = ad.vf;
                vdesc.attributes[ad.loc].offset = 0;
                vdesc.attributes[ad.loc].bufferIndex = (NSUInteger)ad.streamIdx;
                vdesc.layouts[ad.streamIdx].stride = ad.stride;
                vdesc.layouts[ad.streamIdx].stepFunction = MTLVertexStepFunctionPerVertex;
            }
            MTLRenderPipelineDescriptor* rpd = [[MTLRenderPipelineDescriptor alloc] init];
            rpd.vertexFunction = prog.vertexFunc;
            rpd.fragmentFunction = prog.fragmentFunc;
            rpd.vertexDescriptor = vdesc;
            MTLColorWriteMask cwm = MTLColorWriteMaskNone;
            if (ctx.colorMask[0]) cwm |= MTLColorWriteMaskRed;
            if (ctx.colorMask[1]) cwm |= MTLColorWriteMaskGreen;
            if (ctx.colorMask[2]) cwm |= MTLColorWriteMaskBlue;
            if (ctx.colorMask[3]) cwm |= MTLColorWriteMaskAlpha;

            uint32_t numRT = (uint32_t)std::min<size_t>(rtColorCount, prog.transpiled.numColorOutputs);
            for (uint32_t i = 0; i < numRT; i++) {
                rpd.colorAttachments[i].pixelFormat = rtColors[i].pixelFormat;
                rpd.colorAttachments[i].writeMask = cwm;
                if (ctx.blendEnabled) {
                    rpd.colorAttachments[i].blendingEnabled = YES;
                    rpd.colorAttachments[i].sourceRGBBlendFactor = ToMTLBlendFactor(ctx.blendSrcRGB);
                    rpd.colorAttachments[i].destinationRGBBlendFactor = ToMTLBlendFactor(ctx.blendDstRGB);
                    rpd.colorAttachments[i].rgbBlendOperation = ToMTLBlendOp(ctx.blendEqRGB);
                    rpd.colorAttachments[i].sourceAlphaBlendFactor = ToMTLBlendFactor(ctx.blendSrcA);
                    rpd.colorAttachments[i].destinationAlphaBlendFactor = ToMTLBlendFactor(ctx.blendDstA);
                    rpd.colorAttachments[i].alphaBlendOperation = ToMTLBlendOp(ctx.blendEqA);
                }
            }
            if (rtDepth) rpd.depthAttachmentPixelFormat = rtDepth.pixelFormat;
            if (rtStencil && (rtStencil.pixelFormat == MTLPixelFormatDepth32Float_Stencil8 ||
                              rtStencil.pixelFormat == MTLPixelFormatStencil8)) {
                rpd.stencilAttachmentPixelFormat = rtStencil.pixelFormat;
            }
            NSError* err = nil;
            pso = [ctx.device newRenderPipelineStateWithDescriptor:rpd error:&err];
            if (!pso) {
                fprintf(stderr, "[Shank1Metal] PSO creation failed for prog %u: %s\n",
                        prog.glId, err ? [[err localizedDescription] UTF8String] : "unknown");
                return false;
            }
            ctx.pipelineCache[psoKey] = pso;
        }
    }

    if (ctx.boundPSO != pso) {
        [ctx.currentEncoder setRenderPipelineState:pso];
        ctx.boundPSO = pso;
    }

    SysUniformsGPU sysU{};
    sysU.flipY = isDefault ? 1.0f : -1.0f;
    sysU.alphaTestFunc = ctx.alphaTestEnabled ? (int32_t)ctx.alphaTestFunc : 0;
    sysU.alphaTestRef = ctx.alphaTestRef;
    sysU.rtSize[0] = (float)rtW;
    sysU.rtSize[1] = (float)rtH;

    [ctx.currentEncoder setVertexBytes:&sysU length:sizeof(sysU) atIndex:29];
    [ctx.currentEncoder setFragmentBytes:&sysU length:sizeof(sysU) atIndex:29];

    auto bindStageUniforms = [&](const std::vector<uint8_t>& ubuf, bool isVS) {
        if (ubuf.empty()) return;
        if (ubuf.size() <= 4096) {
            if (isVS) [ctx.currentEncoder setVertexBytes:ubuf.data() length:ubuf.size() atIndex:30];
            else [ctx.currentEncoder setFragmentBytes:ubuf.data() length:ubuf.size() atIndex:30];
        } else {
            id<MTLBuffer> mb = nil;
            uint32_t off = 0;
            AllocateTransient((uint32_t)ubuf.size(), 16, mb, off);
            std::memcpy((uint8_t*)[mb contents] + off, ubuf.data(), ubuf.size());
            if (isVS) [ctx.currentEncoder setVertexBuffer:mb offset:off atIndex:30];
            else [ctx.currentEncoder setFragmentBuffer:mb offset:off atIndex:30];
        }
    };
    bindStageUniforms(prog.vsUniformData, true);
    bindStageUniforms(prog.fsUniformData, false);

    for (const auto& s : prog.transpiled.samplers) {
        uint32_t unit = (uint32_t)std::max(0, s.boundTextureUnit);
        uint32_t texId = (unit < kMaxTextureUnits) ? ctx.boundTextures2D[unit] : 0;
        id<MTLTexture> mtlTex = ctx.dummyBlackTexture;
        id<MTLSamplerState> mtlSmp = ctx.blitSamplerLinear;
        if (texId != 0) {
            auto tit = ctx.textures.find(texId);
            if (tit != ctx.textures.end() && tit->second.mtlView) {
                mtlTex = tit->second.mtlView;
                mtlSmp = GetOrCreateSampler(tit->second);
            }
        }
        if (s.vsSlot >= 0) {
            [ctx.currentEncoder setVertexTexture:mtlTex atIndex:(NSUInteger)s.vsSlot];
            [ctx.currentEncoder setVertexSamplerState:mtlSmp atIndex:(NSUInteger)s.vsSlot];
        }
        if (s.psSlot >= 0) {
            NSUInteger ps = (NSUInteger)s.psSlot;
            if (ps < kMaxTextureUnits) {
                if (ctx.boundFragTex[ps] != mtlTex) {
                    [ctx.currentEncoder setFragmentTexture:mtlTex atIndex:ps];
                    ctx.boundFragTex[ps] = mtlTex;
                }
                if (ctx.boundFragSampler[ps] != mtlSmp) {
                    [ctx.currentEncoder setFragmentSamplerState:mtlSmp atIndex:ps];
                    ctx.boundFragSampler[ps] = mtlSmp;
                }
            } else {
                [ctx.currentEncoder setFragmentTexture:mtlTex atIndex:ps];
                [ctx.currentEncoder setFragmentSamplerState:mtlSmp atIndex:ps];
            }
        }
    }
    return true;
}

static bool UploadStreamsRange(const BoundStream streams[kMaxVertexAttribs], uint32_t streamCount,
                               uint32_t first, uint32_t count, bool allowVboSlice = false) {
    auto& ctx = GetMetalContext();
    bool rebaseToFirst = false;
    if (allowVboSlice && count > 0) {
        bool hasUncachedDynamicVBO = false;
        bool allFourAligned = true;
        for (uint32_t i = 0; i < streamCount; i++) {
            const auto& bs = streams[i];
            if (bs.bufferId == 0) {
                hasUncachedDynamicVBO = true;
                continue;
            }
            if (((bs.vboBaseOffset + first * bs.stride) & 3u) != 0) {
                allFourAligned = false;
            }
            auto bit = ctx.buffers.find(bs.bufferId);
            if (bit != ctx.buffers.end()) {
                const auto& b = bit->second;
                if (b.staticMtlBuffer == nil && b.uploadCount > 1 &&
                    !(b.ringFrame == ctx.frameCount && b.ringGen == b.uploadCount && b.ringBuf != nil)) {
                    hasUncachedDynamicVBO = true;
                }
            }
        }
        rebaseToFirst = hasUncachedDynamicVBO && allFourAligned;
    }

    uint32_t endVert = first + count;
    for (uint32_t i = 0; i < streamCount; i++) {
        const auto& bs = streams[i];
        if (bs.bufferId != 0) {
            auto bit = ctx.buffers.find(bs.bufferId);
            if (bit == ctx.buffers.end() || bs.vboBaseOffset >= bit->second.data.size()) continue;
            BufferObj& b = bit->second;
            uint32_t sliceShift = rebaseToFirst ? (first * bs.stride) : 0u;
            uint32_t startByte = bs.vboBaseOffset + sliceShift;

            if (rebaseToFirst && count > 0 && b.staticMtlBuffer == nil && b.uploadCount > 1 &&
                !(b.ringFrame == ctx.frameCount && b.ringGen == b.uploadCount && b.ringBuf != nil)) {
                if (startByte < b.data.size()) {
                    uint32_t sliceBytes = (count - 1u) * bs.stride + bs.maxElemEnd;
                    uint32_t avail = (uint32_t)(b.data.size() - startByte);
                    uint32_t copyBytes = std::min(sliceBytes, avail);
                    if (copyBytes > 0 && copyBytes * 4u < b.data.size()) {
                        id<MTLBuffer> vbBuf = nil;
                        uint32_t vbOff = 0;
                        AllocateTransient(copyBytes, 16, vbBuf, vbOff);
                        std::memcpy((uint8_t*)[vbBuf contents] + vbOff, b.data.data() + startByte, copyBytes);
                        b.lastDrawFrame = ctx.frameCount;
                        [ctx.currentEncoder setVertexBuffer:vbBuf
                                                     offset:vbOff
                                                    atIndex:(NSUInteger)bs.mtlBufferSlot];
                        continue;
                    }
                }
            }

            id<MTLBuffer> vbBuf = nil;
            uint32_t vbOff = 0;
            if (ResolveBufferObj(b, vbBuf, vbOff)) {
                [ctx.currentEncoder setVertexBuffer:vbBuf
                                             offset:vbOff + startByte
                                            atIndex:(NSUInteger)bs.mtlBufferSlot];
            }
            continue;
        }
        const uint8_t* srcPtr = bs.clientBase;
        uint32_t availBytes = (endVert > 0) ? ((endVert - 1) * bs.stride + bs.maxElemEnd) : 0;
        if (!srcPtr || availBytes == 0) continue;

        uint32_t startByte = first * bs.stride;
        uint32_t copyBytes = count * bs.stride;
        if (startByte >= availBytes) continue;
        copyBytes = std::min(copyBytes, availBytes - startByte);

        id<MTLBuffer> vbBuf = nil;
        uint32_t vbOff = 0;
        AllocateTransient(copyBytes, 16, vbBuf, vbOff);
        std::memcpy((uint8_t*)[vbBuf contents] + vbOff, srcPtr + startByte, copyBytes);
        [ctx.currentEncoder setVertexBuffer:vbBuf offset:vbOff atIndex:(NSUInteger)bs.mtlBufferSlot];
    }
    return rebaseToFirst;
}

static void mgl_glDrawArrays(uint32_t mode, int32_t first, int32_t count) {
    if (count <= 0 || first < 0) return;
    auto& ctx = GetMetalContext();
    auto pit = ctx.programs.find(ctx.currentProgram);
    if (pit == ctx.programs.end() || !pit->second.linked) return;

    BoundStream streams[kMaxVertexAttribs];
    uint32_t streamCount = 0;
    bool allVBO = true;
    uint32_t rtW = 0, rtH = 0;
    if (!PrepareDrawState(pit->second, streams, streamCount, allVBO, rtW, rtH)) return;
    bool rebased = UploadStreamsRange(streams, streamCount, (uint32_t)first, (uint32_t)count, true);

    ctx.drawCallCount++;
    uint32_t vCount = (uint32_t)count;
    uint32_t vStart = (allVBO && !rebased && first > 0) ? (uint32_t)first : 0u;
    switch (mode) {
        case kGL_POINTS:
            [ctx.currentEncoder drawPrimitives:MTLPrimitiveTypePoint vertexStart:vStart vertexCount:vCount];
            break;
        case kGL_LINES:
            [ctx.currentEncoder drawPrimitives:MTLPrimitiveTypeLine vertexStart:vStart vertexCount:vCount];
            break;
        case kGL_LINE_STRIP:
            [ctx.currentEncoder drawPrimitives:MTLPrimitiveTypeLineStrip vertexStart:vStart vertexCount:vCount];
            break;
        case kGL_TRIANGLES:
            [ctx.currentEncoder drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:vStart vertexCount:vCount];
            break;
        case kGL_TRIANGLE_STRIP:
            [ctx.currentEncoder drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:vStart vertexCount:vCount];
            break;
        case kGL_TRIANGLE_FAN: {
            if (vCount < 3) break;
            uint32_t tris = vCount - 2;
            uint32_t idxBytes = tris * 3 * sizeof(uint32_t);
            id<MTLBuffer> ib = nil;
            uint32_t ibOff = 0;
            AllocateTransient(idxBytes, 4, ib, ibOff);
            uint32_t* idx = (uint32_t*)((uint8_t*)[ib contents] + ibOff);
            for (uint32_t t = 0; t < tris; t++) {
                idx[t * 3 + 0] = vStart + 0;
                idx[t * 3 + 1] = vStart + t + 1;
                idx[t * 3 + 2] = vStart + t + 2;
            }
            [ctx.currentEncoder drawIndexedPrimitives:MTLPrimitiveTypeTriangle
                                           indexCount:tris * 3
                                             indexType:MTLIndexTypeUInt32
                                          indexBuffer:ib
                                    indexBufferOffset:ibOff];
            break;
        }
        case kGL_QUADS: {
            uint32_t quads = vCount / 4;
            if (quads == 0) break;
            uint32_t idxBytes = quads * 6 * sizeof(uint32_t);
            id<MTLBuffer> ib = nil;
            uint32_t ibOff = 0;
            AllocateTransient(idxBytes, 4, ib, ibOff);
            uint32_t* idx = (uint32_t*)((uint8_t*)[ib contents] + ibOff);
            for (uint32_t q = 0; q < quads; q++) {
                uint32_t base = vStart + q * 4;
                idx[q * 6 + 0] = base + 0;
                idx[q * 6 + 1] = base + 1;
                idx[q * 6 + 2] = base + 2;
                idx[q * 6 + 3] = base + 0;
                idx[q * 6 + 4] = base + 2;
                idx[q * 6 + 5] = base + 3;
            }
            [ctx.currentEncoder drawIndexedPrimitives:MTLPrimitiveTypeTriangle
                                           indexCount:quads * 6
                                             indexType:MTLIndexTypeUInt32
                                          indexBuffer:ib
                                    indexBufferOffset:ibOff];
            break;
        }
        default:
            break;
    }
}

static void mgl_glDrawElements(uint32_t mode, int32_t count, uint32_t type, const void* indices) {
    if (count <= 0) return;
    auto& ctx = GetMetalContext();
    auto pit = ctx.programs.find(ctx.currentProgram);
    if (pit == ctx.programs.end() || !pit->second.linked) return;

    MTLPrimitiveType mtlPrim = MTLPrimitiveTypeTriangle;
    bool nativePrim = true;
    if (mode == kGL_POINTS) mtlPrim = MTLPrimitiveTypePoint;
    else if (mode == kGL_LINES) mtlPrim = MTLPrimitiveTypeLine;
    else if (mode == kGL_LINE_STRIP) mtlPrim = MTLPrimitiveTypeLineStrip;
    else if (mode == kGL_TRIANGLES) mtlPrim = MTLPrimitiveTypeTriangle;
    else if (mode == kGL_TRIANGLE_STRIP) mtlPrim = MTLPrimitiveTypeTriangleStrip;
    else nativePrim = false;

    // Fast path: native IBO + native primitive + (UInt16 or UInt32)
    if (nativePrim && ctx.boundElementArrayBuffer != 0 &&
        (type == kGL_UNSIGNED_SHORT || type == kGL_UNSIGNED_INT)) {
        auto bit = ctx.buffers.find(ctx.boundElementArrayBuffer);
        if (bit == ctx.buffers.end()) return;
        size_t off = (size_t)(uintptr_t)indices;
        uint32_t elemBytes = (type == kGL_UNSIGNED_SHORT) ? 2u : 4u;
        if (off < bit->second.data.size() &&
            (size_t)count * elemBytes <= bit->second.data.size() - off &&
            (off % elemBytes) == 0) {
            BoundStream streams[kMaxVertexAttribs];
            uint32_t streamCount = 0;
            bool allVBO = true;
            uint32_t rtW = 0, rtH = 0;
            if (!PrepareDrawState(pit->second, streams, streamCount, allVBO, rtW, rtH)) return;
            if (allVBO) {
                id<MTLBuffer> ibBuf = nil;
                uint32_t ibBaseOff = 0;
                if (ResolveBufferObj(bit->second, ibBuf, ibBaseOff)) {
                    UploadStreamsRange(streams, streamCount, 0, 0);
                    ctx.drawCallCount++;
                    [ctx.currentEncoder drawIndexedPrimitives:mtlPrim
                                                   indexCount:(uint32_t)count
                                                    indexType:(type == kGL_UNSIGNED_SHORT ? MTLIndexTypeUInt16 : MTLIndexTypeUInt32)
                                                  indexBuffer:ibBuf
                                            indexBufferOffset:ibBaseOff + (uint32_t)off];
                    return;
                }
            }
        }
    }

    const uint8_t* rawIdx = nullptr;
    if (ctx.boundElementArrayBuffer != 0) {
        auto bit = ctx.buffers.find(ctx.boundElementArrayBuffer);
        if (bit == ctx.buffers.end()) return;
        size_t off = (size_t)(uintptr_t)indices;
        if (off >= bit->second.data.size()) return;
        rawIdx = bit->second.data.data() + off;
    } else {
        rawIdx = (const uint8_t*)indices;
    }
    if (!rawIdx) return;

    static std::vector<uint32_t> s_idx32;
    static std::vector<uint32_t> s_expanded;
    s_idx32.resize((size_t)count);
    uint32_t maxVert = 0;
    for (int32_t i = 0; i < count; ++i) {
        uint32_t v = 0;
        if (type == kGL_UNSIGNED_BYTE) v = rawIdx[i];
        else if (type == kGL_UNSIGNED_SHORT) { uint16_t u; std::memcpy(&u, rawIdx + i * 2, 2); v = u; }
        else { std::memcpy(&v, rawIdx + i * 4, 4); }
        s_idx32[(size_t)i] = v;
        if (v > maxVert) maxVert = v;
    }

    BoundStream streams[kMaxVertexAttribs];
    uint32_t streamCount = 0;
    bool allVBO = true;
    uint32_t rtW = 0, rtH = 0;
    if (!PrepareDrawState(pit->second, streams, streamCount, allVBO, rtW, rtH)) return;
    UploadStreamsRange(streams, streamCount, 0, maxVert + 1u);

    ctx.drawCallCount++;
    const uint32_t* finalIdx = s_idx32.data();
    uint32_t finalCount = (uint32_t)count;

    if (mode == kGL_TRIANGLE_FAN && count >= 3) {
        s_expanded.clear();
        s_expanded.reserve(((size_t)count - 2) * 3);
        for (int32_t i = 1; i + 1 < count; ++i) {
            s_expanded.push_back(s_idx32[0]);
            s_expanded.push_back(s_idx32[(size_t)i]);
            s_expanded.push_back(s_idx32[(size_t)i + 1]);
        }
        finalIdx = s_expanded.data();
        finalCount = (uint32_t)s_expanded.size();
    } else if (mode == kGL_QUADS && count >= 4) {
        int32_t quads = count / 4;
        s_expanded.clear();
        s_expanded.reserve((size_t)quads * 6);
        for (int32_t q = 0; q < quads; ++q) {
            uint32_t i0 = s_idx32[(size_t)q * 4 + 0];
            uint32_t i1 = s_idx32[(size_t)q * 4 + 1];
            uint32_t i2 = s_idx32[(size_t)q * 4 + 2];
            uint32_t i3 = s_idx32[(size_t)q * 4 + 3];
            s_expanded.push_back(i0); s_expanded.push_back(i1); s_expanded.push_back(i2);
            s_expanded.push_back(i0); s_expanded.push_back(i2); s_expanded.push_back(i3);
        }
        finalIdx = s_expanded.data();
        finalCount = (uint32_t)s_expanded.size();
    }

    if (finalCount == 0) return;
    id<MTLBuffer> ib = nil;
    uint32_t ibOff = 0;
    AllocateTransient(finalCount * (uint32_t)sizeof(uint32_t), 4, ib, ibOff);
    std::memcpy((uint8_t*)[ib contents] + ibOff, finalIdx, finalCount * sizeof(uint32_t));
    [ctx.currentEncoder drawIndexedPrimitives:mtlPrim
                                   indexCount:finalCount
                                    indexType:MTLIndexTypeUInt32
                                  indexBuffer:ib
                            indexBufferOffset:ibOff];
}

static void mgl_glDrawRangeElements(uint32_t mode, uint32_t /*start*/, uint32_t /*end*/,
                                    int32_t count, uint32_t type, const void* indices) {
    mgl_glDrawElements(mode, count, type, indices);
}

// Debug stubs
static void mgl_glDebugMessageCallbackARB(void*, void*) {}
static void mgl_glDebugMessageControlARB(uint32_t, uint32_t, uint32_t, int32_t, const uint32_t*, uint8_t) {}
static void mgl_glStringMarkerGREMEDY(int32_t, const void*) {}

} // extern "C"

struct ProcEntry {
    const char* name;
    void* fn;
};

static const ProcEntry kProcTable[] = {
    {"glActiveTexture", (void*)mgl_glActiveTexture},
    {"glAlphaFunc", (void*)mgl_glAlphaFunc},
    {"glAttachObjectARB", (void*)mgl_glAttachObjectARB},
    {"glAttachShader", (void*)mgl_glAttachShader},
    {"glBindAttribLocation", (void*)mgl_glBindAttribLocation},
    {"glBindAttribLocationARB", (void*)mgl_glBindAttribLocationARB},
    {"glBindBuffer", (void*)mgl_glBindBuffer},
    {"glBindBufferARB", (void*)mgl_glBindBuffer},
    {"glBindFramebufferEXT", (void*)mgl_glBindFramebufferEXT},
    {"glBindRenderbufferEXT", (void*)mgl_glBindRenderbufferEXT},
    {"glBindTexture", (void*)mgl_glBindTexture},
    {"glBlendEquation", (void*)mgl_glBlendEquation},
    {"glBlendEquationSeparate", (void*)mgl_glBlendEquationSeparate},
    {"glBlendFunc", (void*)mgl_glBlendFunc},
    {"glBlendFuncSeparate", (void*)mgl_glBlendFuncSeparate},
    {"glBlitFramebufferEXT", (void*)mgl_glBlitFramebufferEXT},
    {"glBufferData", (void*)mgl_glBufferData},
    {"glBufferDataARB", (void*)mgl_glBufferData},
    {"glBufferParameteriAPPLE", (void*)mgl_glBufferParameteriAPPLE},
    {"glBufferSubData", (void*)mgl_glBufferSubData},
    {"glBufferSubDataARB", (void*)mgl_glBufferSubData},
    {"glCheckFramebufferStatusEXT", (void*)mgl_glCheckFramebufferStatusEXT},
    {"glClear", (void*)mgl_glClear},
    {"glClearColor", (void*)mgl_glClearColor},
    {"glClearDepth", (void*)mgl_glClearDepth},
    {"glClearStencil", (void*)mgl_glClearStencil},
    {"glClientActiveTexture", (void*)mgl_glClientActiveTexture},
    {"glColorMask", (void*)mgl_glColorMask},
    {"glCompileShader", (void*)mgl_glCompileShader},
    {"glCompileShaderARB", (void*)mgl_glCompileShaderARB},
    {"glCompressedTexImage2D", (void*)mgl_glCompressedTexImage2D},
    {"glCompressedTexSubImage2D", (void*)mgl_glCompressedTexSubImage2D},
    {"glCreateProgram", (void*)mgl_glCreateProgram},
    {"glCreateProgramObjectARB", (void*)mgl_glCreateProgramObjectARB},
    {"glCreateShader", (void*)mgl_glCreateShader},
    {"glCreateShaderObjectARB", (void*)mgl_glCreateShaderObjectARB},
    {"glCullFace", (void*)mgl_glCullFace},
    {"glDebugMessageCallbackARB", (void*)mgl_glDebugMessageCallbackARB},
    {"glDebugMessageControlARB", (void*)mgl_glDebugMessageControlARB},
    {"glDeleteBuffers", (void*)mgl_glDeleteBuffers},
    {"glDeleteBuffersARB", (void*)mgl_glDeleteBuffers},
    {"glDeleteFramebuffersEXT", (void*)mgl_glDeleteFramebuffersEXT},
    {"glDeleteObjectARB", (void*)mgl_glDeleteObjectARB},
    {"glDeleteProgram", (void*)mgl_glDeleteProgram},
    {"glDeleteRenderbuffersEXT", (void*)mgl_glDeleteRenderbuffersEXT},
    {"glDeleteShader", (void*)mgl_glDeleteShader},
    {"glDeleteTextures", (void*)mgl_glDeleteTextures},
    {"glDepthFunc", (void*)mgl_glDepthFunc},
    {"glDepthMask", (void*)mgl_glDepthMask},
    {"glDepthRange", (void*)mgl_glDepthRange},
    {"glDisable", (void*)mgl_glDisable},
    {"glDisableVertexAttribArray", (void*)mgl_glDisableVertexAttribArray},
    {"glDisableVertexAttribArrayARB", (void*)mgl_glDisableVertexAttribArray},
    {"glDrawArrays", (void*)mgl_glDrawArrays},
    {"glDrawBuffer", (void*)mgl_glDrawBuffer},
    {"glDrawBuffers", (void*)mgl_glDrawBuffers},
    {"glDrawBuffersARB", (void*)mgl_glDrawBuffers},
    {"glDrawElements", (void*)mgl_glDrawElements},
    {"glDrawRangeElements", (void*)mgl_glDrawRangeElements},
    {"glEnable", (void*)mgl_glEnable},
    {"glEnableVertexAttribArray", (void*)mgl_glEnableVertexAttribArray},
    {"glEnableVertexAttribArrayARB", (void*)mgl_glEnableVertexAttribArray},
    {"glFinish", (void*)mgl_glFinish},
    {"glFlush", (void*)mgl_glFlush},
    {"glFlushMappedBufferRange", (void*)mgl_glFlushMappedBufferRangeAPPLE},
    {"glFlushMappedBufferRangeAPPLE", (void*)mgl_glFlushMappedBufferRangeAPPLE},
    {"glFramebufferRenderbufferEXT", (void*)mgl_glFramebufferRenderbufferEXT},
    {"glFramebufferTexture2DEXT", (void*)mgl_glFramebufferTexture2DEXT},
    {"glFrontFace", (void*)mgl_glFrontFace},
    {"glGenBuffers", (void*)mgl_glGenBuffers},
    {"glGenBuffersARB", (void*)mgl_glGenBuffers},
    {"glGenFramebuffersEXT", (void*)mgl_glGenFramebuffersEXT},
    {"glGenRenderbuffersEXT", (void*)mgl_glGenRenderbuffersEXT},
    {"glGenTextures", (void*)mgl_glGenTextures},
    {"glGetAttribLocation", (void*)mgl_glGetAttribLocation},
    {"glGetAttribLocationARB", (void*)mgl_glGetAttribLocationARB},
    {"glGetError", (void*)mgl_glGetError},
    {"glGetInfoLogARB", (void*)mgl_glGetInfoLogARB},
    {"glGetIntegerv", (void*)mgl_glGetIntegerv},
    {"glGetObjectParameterivARB", (void*)mgl_glGetObjectParameterivARB},
    {"glGetProgramInfoLog", (void*)mgl_glGetProgramInfoLog},
    {"glGetProgramiv", (void*)mgl_glGetProgramiv},
    {"glGetProgramivARB", (void*)mgl_glGetObjectParameterivARB},
    {"glGetShaderInfoLog", (void*)mgl_glGetShaderInfoLog},
    {"glGetShaderiv", (void*)mgl_glGetShaderiv},
    {"glGetString", (void*)mgl_glGetString},
    {"glGetStringi", (void*)mgl_glGetStringi},
    {"glGetUniformLocation", (void*)mgl_glGetUniformLocation},
    {"glGetUniformLocationARB", (void*)mgl_glGetUniformLocationARB},
    {"glLinkProgram", (void*)mgl_glLinkProgram},
    {"glLinkProgramARB", (void*)mgl_glLinkProgramARB},
    {"glMapBuffer", (void*)mgl_glMapBuffer},
    {"glMapBufferARB", (void*)mgl_glMapBuffer},
    {"glMapBufferRange", (void*)mgl_glMapBufferRange},
    {"glMultiTexCoord4fv", (void*)mgl_glMultiTexCoord4fv},
    {"glPixelStorei", (void*)mgl_glPixelStorei},
    {"glRenderbufferStorageEXT", (void*)mgl_glRenderbufferStorageEXT},
    {"glScissor", (void*)mgl_glScissor},
    {"glShaderSource", (void*)mgl_glShaderSource},
    {"glShaderSourceARB", (void*)mgl_glShaderSourceARB},
    {"glStencilFunc", (void*)mgl_glStencilFunc},
    {"glStencilMask", (void*)mgl_glStencilMask},
    {"glStencilOp", (void*)mgl_glStencilOp},
    {"glStringMarkerGREMEDY", (void*)mgl_glStringMarkerGREMEDY},
    {"glTexEnvf", (void*)mgl_glTexEnvf},
    {"glTexImage2D", (void*)mgl_glTexImage2D},
    {"glTexParameteri", (void*)mgl_glTexParameteri},
    {"glTexSubImage2D", (void*)mgl_glTexSubImage2D},
    {"glUniform1f", (void*)mgl_glUniform1f},
    {"glUniform1fv", (void*)mgl_glUniform1fv},
    {"glUniform1i", (void*)mgl_glUniform1i},
    {"glUniform1iARB", (void*)mgl_glUniform1i},
    {"glUniform1iv", (void*)mgl_glUniform1iv},
    {"glUniform1ivARB", (void*)mgl_glUniform1iv},
    {"glUniform2fv", (void*)mgl_glUniform2fv},
    {"glUniform3fv", (void*)mgl_glUniform3fv},
    {"glUniform4f", (void*)mgl_glUniform4f},
    {"glUniform4fv", (void*)mgl_glUniform4fv},
    {"glUniform4fvARB", (void*)mgl_glUniform4fv},
    {"glUniform4iv", (void*)mgl_glUniform4iv},
    {"glUniform4ivARB", (void*)mgl_glUniform4iv},
    {"glUnmapBuffer", (void*)mgl_glUnmapBuffer},
    {"glUnmapBufferARB", (void*)mgl_glUnmapBuffer},
    {"glUseProgram", (void*)mgl_glUseProgram},
    {"glUseProgramObjectARB", (void*)mgl_glUseProgramObjectARB},
    {"glVertexAttrib4f", (void*)mgl_glVertexAttrib4f},
    {"glVertexAttribPointer", (void*)mgl_glVertexAttribPointer},
    {"glVertexAttribPointerARB", (void*)mgl_glVertexAttribPointer},
    {"glViewport", (void*)mgl_glViewport},
};

void* LookupMetalGLProc(const char* name) {
    if (!name) return nullptr;
    for (const auto& e : kProcTable) {
        if (std::strcmp(e.name, name) == 0) return e.fn;
    }
    // Intentionally return nullptr for GL_ARB_vertex_program/fragment_program (*ARB program funcs)
    // so MojoShader picks glsl120 instead of arb1.
    if (GetMetalContext().debugLog) {
        fprintf(stderr, "[Shank2Metal] SDL_GL_GetProcAddress('%s') -> NULL\n", name);
    }
    return nullptr;
}

} // namespace shank2_metal
