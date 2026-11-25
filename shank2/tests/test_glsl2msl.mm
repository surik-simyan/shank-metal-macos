#import <Metal/Metal.h>
#include <cassert>
#include <cstdio>
#include <string>
#include <unordered_map>

#include "glsl_to_msl.h"

static bool CompileMSL(id<MTLDevice> dev, const char* name, const std::string& msl) {
    NSError* err = nil;
    NSString* src = [NSString stringWithUTF8String:msl.c_str()];
    id<MTLLibrary> lib = [dev newLibraryWithSource:src options:nil error:&err];
    if (!lib) {
        fprintf(stderr, "FAIL [%s] Metal compile error:\n%s\n--- SOURCE ---\n%s\n",
                name, err ? [[err localizedDescription] UTF8String] : "unknown", msl.c_str());
        return false;
    }
    id<MTLFunction> vs = [lib newFunctionWithName:@"vertex_main"];
    id<MTLFunction> fs = [lib newFunctionWithName:@"fragment_main"];
    if (!vs || !fs) {
        fprintf(stderr, "FAIL [%s] missing vertex_main or fragment_main\n", name);
        return false;
    }
    printf("PASS [%s]\n", name);
    return true;
}

int main() {
    id<MTLDevice> dev = MTLCreateSystemDefaultDevice();
    assert(dev != nil);
    printf("Testing on GPU: %s\n", [dev.name UTF8String]);

    int failures = 0;

    // 1. Exact Theora YUV shader (opaque + chromakey green) from shank2
    {
        const std::string vs = R"GLSL(#version 110
attribute vec2 pos;
attribute vec2 tex;
void main() {
gl_Position = vec4(pos.xy, 0.0, 1.0);
gl_TexCoord[0].xy = tex;
}
)GLSL";
        const std::string fs = R"GLSL(#version 110
uniform sampler2D samp0;
uniform sampler2D samp1;
uniform sampler2D samp2;
const vec3 offset = vec3(-0.0625, -0.5, -0.5);
const vec3 Rcoeff = vec3(1.164,  0.000,  1.596);
const vec3 Gcoeff = vec3(1.164, -0.391, -0.813);
const vec3 Bcoeff = vec3(1.164,  2.018,  0.000);
void main() {
    vec2 tcoord;
    vec3 yuv, rgb;
    tcoord = gl_TexCoord[0].xy;
    yuv.x = texture2D(samp0, tcoord).r;
    yuv.y = texture2D(samp1, tcoord).r;
    yuv.z = texture2D(samp2, tcoord).r;
    yuv += offset;
    rgb.r = dot(yuv, Rcoeff);
    rgb.g = dot(yuv, Gcoeff);
    rgb.b = dot(yuv, Bcoeff);
    vec3 colorkey = vec3(0.2, 1.0, 0.0);
    vec3 compare = rgb - colorkey;
    float alpha = dot(compare, compare);
    if (alpha < 0.1 || (rgb.g > 0.7 && alpha < 0.7)) { alpha = 0.0; }
    else {
        compare = rgb - vec3(0.5, 0.5, 0.5);
        colorkey = colorkey - vec3(0.5, 0.5, 0.5);
        alpha = dot(compare, colorkey) / (length(compare) * length(colorkey));
        if (alpha > 0.58) { alpha = 0.0;
        } else { alpha = 1.0; }
    }
    gl_FragColor = vec4(rgb, alpha);
}
)GLSL";
        auto res = shank2_metal::TranspileGLSLProgramToMSL(vs, fs, {{"pos", 0}, {"tex", 1}});
        assert(res.success);
        assert(res.samplers.size() == 3);
        assert(res.attributes.size() == 2);
        assert(res.attributes[0].location == 0 && res.attributes[1].location == 1);
        if (!CompileMSL(dev, "TheoraChromakey", res.mslSource)) failures++;
    }

    // 2. MojoShader-style GLSL 1.20 shader with uniform arrays, MRT gl_FragData, mod, discard
    {
        const std::string vs = R"GLSL(#version 120
attribute vec4 vs_v0;
attribute vec4 vs_v1;
uniform vec4 vs_uniforms_vec4[8];
uniform ivec4 vs_uniforms_ivec4[1];
varying vec4 v_oT0;
varying vec4 v_oC0;
void main() {
    vec4 r0;
    r0.x = dot(vs_v0, vs_uniforms_vec4[0]);
    r0.y = dot(vs_v0, vs_uniforms_vec4[1]);
    r0.z = dot(vs_v0, vs_uniforms_vec4[2]);
    r0.w = dot(vs_v0, vs_uniforms_vec4[3]);
    gl_Position = r0;
    v_oT0 = vs_v1;
    v_oC0 = vs_uniforms_vec4[vs_uniforms_ivec4[0].x + 4];
}
)GLSL";
        const std::string fs = R"GLSL(#version 120
#define texture2DGrad(a,b,c,d) texture2D(a,b)
uniform vec4 ps_uniforms_vec4[2];
uniform sampler2D ps_s0;
uniform sampler2D ps_s1;
varying vec4 v_oT0;
varying vec4 v_oC0;
void main() {
    vec4 c0 = texture2D(ps_s0, mod(v_oT0.xy, vec2(1.0)));
    vec4 c1 = texture2D(ps_s1, v_oT0.zw);
    if (c0.a < 0.01) discard;
    gl_FragData[0] = c0 * v_oC0 * ps_uniforms_vec4[0];
    gl_FragData[1] = c1 * ps_uniforms_vec4[1];
}
)GLSL";
        auto res = shank2_metal::TranspileGLSLProgramToMSL(vs, fs, {});
        assert(res.success);
        assert(res.numColorOutputs == 2);
        assert(res.uniformNameToLocation.count("vs_uniforms_vec4[0]"));
        assert(res.uniformNameToLocation.count("vs_uniforms_vec4[7]"));
        assert(res.uniformNameToLocation.count("ps_s0"));
        assert(res.uniformNameToLocation.count("ps_s1"));
        if (!CompileMSL(dev, "MojoShaderMRT", res.mslSource)) failures++;
    }

    // 3. Exact MojoShader prog_8 + prog_11 (macros, globals, gl_TexCoord[0..5], gl_FrontColor/gl_Color)
    {
        const std::string vs8 = R"GLSL(#version 120
uniform vec4 vs_uniforms_vec4[4];
const vec4 vs_c4 = vec4(1.0, 0.0, 0.5, 0.0);
vec4 vs_r0;
vec4 vs_r1;
#define vs_c0 vs_uniforms_vec4[0]
#define vs_c1 vs_uniforms_vec4[1]
#define vs_c2 vs_uniforms_vec4[2]
#define vs_c3 vs_uniforms_vec4[3]
attribute vec4 vs_v0;
#define vs_o0 gl_Position
attribute vec4 vs_v1;
#define vs_o1 gl_TexCoord[0]
attribute vec4 vs_v2;
#define vs_o2 gl_TexCoord[1]
attribute vec4 vs_v3;
#define vs_o3 gl_TexCoord[2]
attribute vec4 vs_v4;
#define vs_o4 gl_TexCoord[3]
attribute vec4 vs_v5;
#define vs_o5 gl_TexCoord[4]
#define vs_o6 gl_TexCoord[5]
void main() {
    vs_r0 = (vs_v0.xyzx * vs_c4.xxxy) + vs_c4.yyyx;
    vs_o0.z = dot(vs_c2, vs_r0);
    vs_r1.x = dot(vs_c0, vs_r0);
    vs_r1.y = dot(vs_c1, vs_r0);
    vs_r1.w = dot(vs_c3, vs_r0);
    vs_o0.xyw = vs_r1.xyw;
    vs_r0.x = 1.0 / vs_r1.w;
    vs_r0.xy = (vs_r1.xy * vs_r0.xx) + vs_c4.xx;
    vs_o1 = vs_v1;
    vs_o2 = vs_v2;
    vs_o3.xyz = vs_c4.xxy * vs_v3.xyx;
    vs_o3.w = vs_v0.z;
    vs_o4 = vs_v4;
    vs_r0.x = vs_r0.x * vs_c4.z;
    vs_r0.z = (vs_r0.y * -vs_c4.z) + vs_c4.x;
    vs_o5.xy = vs_r0.xz;
    vs_o6 = vs_v5;
}
)GLSL";
        const std::string fs8 = R"GLSL(#version 120
vec4 ps_r0;
vec4 ps_r1;
uniform sampler2D ps_s0;
#define ps_v0 gl_TexCoord[0]
#define ps_oC0 gl_FragColor
#define ps_v1 gl_TexCoord[1]
#define ps_v2 gl_TexCoord[2]
#define ps_v3 gl_TexCoord[5]
void main() {
    ps_r0 = texture2D(ps_s0, ps_v2.xy);
    ps_r1 = ps_v0;
    ps_r0 = (ps_r0 * ps_r1) + ps_v1;
    ps_oC0 = ps_r0 * ps_v3;
}
)GLSL";
        auto r8 = shank2_metal::TranspileGLSLProgramToMSL(vs8, fs8, {});
        assert(r8.success);
        if (!CompileMSL(dev, "MojoShaderProg8", r8.mslSource)) failures++;

        const std::string vs11 = R"GLSL(#version 120
uniform vec4 vs_uniforms_vec4[4];
const vec4 vs_c4 = vec4(1.0, 0.0, 0.0, 0.0);
vec4 vs_r0;
#define vs_c0 vs_uniforms_vec4[0]
#define vs_c1 vs_uniforms_vec4[1]
#define vs_c2 vs_uniforms_vec4[2]
#define vs_c3 vs_uniforms_vec4[3]
attribute vec4 vs_v0;
#define vs_o0 gl_Position
attribute vec4 vs_v1;
#define vs_o1 gl_FrontColor
#define vs_o2 gl_TexCoord[0]
void main() {
    vs_r0 = (vs_v0.xyzx * vs_c4.xxxy) + vs_c4.yyyx;
    vs_o0.x = dot(vs_c0, vs_r0);
    vs_o0.y = dot(vs_c1, vs_r0);
    vs_o0.z = dot(vs_c2, vs_r0);
    vs_o0.w = dot(vs_c3, vs_r0);
    vs_o1 = vs_v1;
    vs_o2.x = vs_v0.z;
}
)GLSL";
        const std::string fs11 = R"GLSL(#version 120
#define ps_v0 gl_Color
#define ps_oC0 gl_FragColor
void main() {
    ps_oC0 = ps_v0;
}
)GLSL";
        auto r11 = shank2_metal::TranspileGLSLProgramToMSL(vs11, fs11, {});
        assert(r11.success);
        if (!CompileMSL(dev, "MojoShaderProg11", r11.mslSource)) failures++;
    }

    return failures == 0 ? 0 : 1;
}
