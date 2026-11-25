#include "glsl_to_msl.h"

#include <algorithm>
#include <cctype>
#include <set>
#include <sstream>
#include <unordered_set>

namespace shank2_metal {
namespace {

struct DeclVar {
    std::string qualifier; // attribute, varying, uniform, const, or "" (global temp)
    std::string type;
    std::string name;
    uint32_t arrayCount = 1;
    bool isArray = false;
    std::string initExpr; // for const
};

struct ParsedStage {
    ShaderStage stage;
    std::vector<std::string> defines; // non-object defines if any
    std::vector<DeclVar> attributes;
    std::vector<DeclVar> varyings;
    std::vector<DeclVar> uniforms;
    std::vector<DeclVar> globals; // global const or global temp vars (vs_r0, ps_r0)
    std::string helperCode;       // any helper functions before main
    std::string mainBody;         // body inside void main() { ... }
    bool usesFragCoord = false;
    bool usesFragData = false;
    uint32_t maxFragDataIndex = 0;
    bool usesColor = false;
    std::set<int> usedTexCoords;
};

uint32_t AlignUp(uint32_t v, uint32_t align) {
    return (v + align - 1) & ~(align - 1);
}

UniformType ParseUniformType(const std::string& t) {
    if (t == "float") return UniformType::Float;
    if (t == "vec2") return UniformType::Vec2;
    if (t == "vec3") return UniformType::Vec3;
    if (t == "vec4") return UniformType::Vec4;
    if (t == "int") return UniformType::Int;
    if (t == "ivec2") return UniformType::IVec2;
    if (t == "ivec3") return UniformType::IVec3;
    if (t == "ivec4") return UniformType::IVec4;
    if (t == "bool") return UniformType::Bool;
    if (t == "bvec2") return UniformType::BVec2;
    if (t == "bvec3") return UniformType::BVec3;
    if (t == "bvec4") return UniformType::BVec4;
    if (t == "mat2") return UniformType::Mat2;
    if (t == "mat3") return UniformType::Mat3;
    if (t == "mat4") return UniformType::Mat4;
    if (t == "sampler2D") return UniformType::Sampler2D;
    return UniformType::Vec4;
}

std::string GLSLTypeToMSLUniformFieldType(const std::string& t) {
    if (t == "float") return "float";
    if (t == "vec2") return "float2";
    if (t == "vec3") return "float3";
    if (t == "vec4") return "float4";
    if (t == "int" || t == "bool") return "int";
    if (t == "ivec2" || t == "bvec2") return "int2";
    if (t == "ivec3" || t == "bvec3") return "int3";
    if (t == "ivec4" || t == "bvec4") return "int4";
    if (t == "mat2") return "float2x2";
    if (t == "mat3") return "float3x3";
    if (t == "mat4") return "float4x4";
    return t;
}

std::string GLSLTypeToMSLValueType(const std::string& t) {
    if (t == "vec2") return "float2";
    if (t == "vec3") return "float3";
    if (t == "vec4") return "float4";
    if (t == "ivec2") return "int2";
    if (t == "ivec3") return "int3";
    if (t == "ivec4") return "int4";
    if (t == "bvec2") return "bool2";
    if (t == "bvec3") return "bool3";
    if (t == "bvec4") return "bool4";
    if (t == "mat2") return "float2x2";
    if (t == "mat3") return "float3x3";
    if (t == "mat4") return "float4x4";
    return t;
}

void TypeSizeAlignMSL(UniformType ut, uint32_t& outSize, uint32_t& outAlign) {
    switch (ut) {
        case UniformType::Float:
        case UniformType::Int:
        case UniformType::Bool:
            outSize = 4; outAlign = 4; break;
        case UniformType::Vec2:
        case UniformType::IVec2:
        case UniformType::BVec2:
            outSize = 8; outAlign = 8; break;
        case UniformType::Vec3:
        case UniformType::IVec3:
        case UniformType::BVec3:
            outSize = 16; outAlign = 16; break;
        case UniformType::Vec4:
        case UniformType::IVec4:
        case UniformType::BVec4:
            outSize = 16; outAlign = 16; break;
        case UniformType::Mat2:
            outSize = 16; outAlign = 8; break;
        case UniformType::Mat3:
            outSize = 48; outAlign = 16; break;
        case UniformType::Mat4:
            outSize = 64; outAlign = 16; break;
        case UniformType::Sampler2D:
            outSize = 0; outAlign = 1; break;
    }
}

std::string StripComments(const std::string& src) {
    std::string out;
    out.reserve(src.size());
    size_t i = 0;
    const size_t n = src.size();
    while (i < n) {
        if (i + 1 < n && src[i] == '/' && src[i + 1] == '/') {
            i += 2;
            while (i < n && src[i] != '\n') i++;
        } else if (i + 1 < n && src[i] == '/' && src[i + 1] == '*') {
            i += 2;
            while (i + 1 < n && !(src[i] == '*' && src[i + 1] == '/')) i++;
            if (i + 1 < n) i += 2;
        } else {
            out.push_back(src[i++]);
        }
    }
    return out;
}

std::string Trim(const std::string& s) {
    size_t a = 0;
    while (a < s.size() && std::isspace((unsigned char)s[a])) a++;
    size_t b = s.size();
    while (b > a && std::isspace((unsigned char)s[b - 1])) b--;
    return s.substr(a, b - a);
}

bool IsIdentStart(char c) {
    return std::isalpha((unsigned char)c) || c == '_';
}

bool IsIdentChar(char c) {
    return std::isalnum((unsigned char)c) || c == '_';
}

// Expand object-like #define macros sequentially on token boundaries
std::string ExpandObjectMacros(const std::string& src,
                               const std::unordered_map<std::string, std::string>& macros) {
    if (macros.empty()) return src;
    std::string out;
    out.reserve(src.size());
    const size_t n = src.size();
    size_t i = 0;
    while (i < n) {
        char c = src[i];
        bool afterDot = false;
        if (!out.empty()) {
            size_t k = out.size();
            while (k > 0 && std::isspace((unsigned char)out[k - 1])) k--;
            if (k > 0 && out[k - 1] == '.') afterDot = true;
        }
        if (IsIdentStart(c)) {
            size_t j = i;
            while (j < n && IsIdentChar(src[j])) j++;
            std::string id = src.substr(i, j - i);
            if (!afterDot) {
                auto it = macros.find(id);
                if (it != macros.end()) {
                    out += it->second;
                    i = j;
                    continue;
                }
            }
            out += id;
            i = j;
        } else {
            out.push_back(c);
            i++;
        }
    }
    return out;
}

ParsedStage ParseGLSLStage(const std::string& rawSrc, ShaderStage stage) {
    ParsedStage ps;
    ps.stage = stage;

    std::string clean = StripComments(rawSrc);
    std::istringstream iss(clean);
    std::string line;
    std::string nonPP;
    std::unordered_map<std::string, std::string> objectMacros;

    while (std::getline(iss, line)) {
        std::string t = Trim(line);
        if (!t.empty() && t[0] == '#') {
            if (t.rfind("#version", 0) == 0 || t.rfind("#extension", 0) == 0) {
                continue;
            }
            if (t.rfind("#define", 0) == 0) {
                if (t.find("texture2DGrad") != std::string::npos ||
                    t.find("texture2DProjGrad") != std::string::npos) {
                    continue;
                }
                // Parse `#define NAME VALUE`
                std::string rest = Trim(t.substr(7));
                size_t sp = 0;
                while (sp < rest.size() && IsIdentChar(rest[sp])) sp++;
                std::string macroName = rest.substr(0, sp);
                if (!macroName.empty() && (sp == rest.size() || rest[sp] != '(')) {
                    std::string macroVal = Trim(rest.substr(sp));
                    // Expand previously defined macros inside macroVal
                    objectMacros[macroName] = ExpandObjectMacros(macroVal, objectMacros);
                    continue;
                }
                ps.defines.push_back(t);
                continue;
            }
            nonPP += t + "\n";
        } else {
            nonPP += ExpandObjectMacros(line, objectMacros) + "\n";
        }
    }

    // Locate `void main(...)`
    size_t mainPos = std::string::npos;
    {
        size_t pos = 0;
        while (pos < nonPP.size()) {
            size_t found = nonPP.find("main", pos);
            if (found == std::string::npos) break;
            bool leftOk = (found == 0 || !IsIdentChar(nonPP[found - 1]));
            bool rightOk = (found + 4 >= nonPP.size() || !IsIdentChar(nonPP[found + 4]));
            if (leftOk && rightOk) {
                size_t p = found + 4;
                while (p < nonPP.size() && std::isspace((unsigned char)nonPP[p])) p++;
                if (p < nonPP.size() && nonPP[p] == '(') {
                    size_t b = found;
                    while (b > 0 && std::isspace((unsigned char)nonPP[b - 1])) b--;
                    if (b >= 4 && nonPP.substr(b - 4, 4) == "void" &&
                        (b - 4 == 0 || !IsIdentChar(nonPP[b - 5]))) {
                        mainPos = b - 4;
                        break;
                    }
                }
            }
            pos = found + 4;
        }
    }

    std::string topLevel = (mainPos != std::string::npos) ? nonPP.substr(0, mainPos) : nonPP;
    if (mainPos != std::string::npos) {
        size_t braceStart = nonPP.find('{', mainPos);
        if (braceStart != std::string::npos) {
            int depth = 0;
            size_t i = braceStart;
            for (; i < nonPP.size(); i++) {
                if (nonPP[i] == '{') depth++;
                else if (nonPP[i] == '}') {
                    depth--;
                    if (depth == 0) break;
                }
            }
            if (i > braceStart) {
                ps.mainBody = nonPP.substr(braceStart + 1, i - braceStart - 1);
            }
        }
    }

    // Parse top-level statements separated by ';' (or function bodies with '{...}')
    size_t idx = 0;
    const size_t n = topLevel.size();
    while (idx < n) {
        while (idx < n && std::isspace((unsigned char)topLevel[idx])) idx++;
        if (idx >= n) break;

        if (topLevel[idx] == '#') {
            size_t eol = topLevel.find('\n', idx);
            if (eol == std::string::npos) eol = n;
            ps.helperCode += topLevel.substr(idx, eol - idx + 1);
            idx = eol + 1;
            continue;
        }

        size_t start = idx;
        bool isFunc = false;
        while (idx < n && topLevel[idx] != ';') {
            if (topLevel[idx] == '{') {
                isFunc = true;
                int depth = 0;
                while (idx < n) {
                    if (topLevel[idx] == '{') depth++;
                    else if (topLevel[idx] == '}') {
                        depth--;
                        if (depth == 0) {
                            idx++;
                            break;
                        }
                    }
                    idx++;
                }
                break;
            }
            idx++;
        }

        if (isFunc) {
            ps.helperCode += topLevel.substr(start, idx - start) + "\n";
            continue;
        }

        std::string stmt = Trim(topLevel.substr(start, idx - start));
        if (idx < n && topLevel[idx] == ';') idx++;
        if (stmt.empty()) continue;

        std::vector<std::string> tokens;
        {
            size_t p = 0;
            while (p < stmt.size()) {
                while (p < stmt.size() && std::isspace((unsigned char)stmt[p])) p++;
                if (p >= stmt.size()) break;
                if (IsIdentStart(stmt[p])) {
                    size_t q = p;
                    while (q < stmt.size() && IsIdentChar(stmt[q])) q++;
                    tokens.push_back(stmt.substr(p, q - p));
                    p = q;
                } else {
                    break;
                }
            }
        }

        if (tokens.size() >= 2) {
            size_t ti = 0;
            std::string qual;
            if (tokens[ti] == "attribute" || tokens[ti] == "varying" ||
                tokens[ti] == "uniform" || tokens[ti] == "const") {
                qual = tokens[ti++];
            }
            if (ti < tokens.size() &&
                (tokens[ti] == "lowp" || tokens[ti] == "mediump" || tokens[ti] == "highp")) {
                ti++;
            }
            if (ti < tokens.size()) {
                std::string type = tokens[ti++];
                size_t typePos = stmt.find(type);
                size_t restPos = (typePos != std::string::npos) ? typePos + type.size() : stmt.size();
                std::string rest = Trim(stmt.substr(restPos));

                std::string initExpr;
                size_t eqPos = rest.find('=');
                if (eqPos != std::string::npos) {
                    initExpr = Trim(rest.substr(eqPos + 1));
                    rest = Trim(rest.substr(0, eqPos));
                }

                std::istringstream nameIss(rest);
                std::string item;
                while (std::getline(nameIss, item, ',')) {
                    item = Trim(item);
                    if (item.empty()) continue;
                    DeclVar dv;
                    dv.qualifier = qual;
                    dv.type = type;
                    dv.initExpr = initExpr;
                    size_t br = item.find('[');
                    if (br != std::string::npos) {
                        dv.isArray = true;
                        dv.name = Trim(item.substr(0, br));
                        size_t brEnd = item.find(']', br);
                        if (brEnd != std::string::npos) {
                            std::string cntStr = Trim(item.substr(br + 1, brEnd - br - 1));
                            dv.arrayCount = std::max(1, std::atoi(cntStr.c_str()));
                        }
                    } else {
                        dv.name = item;
                    }
                    if (qual == "attribute") ps.attributes.push_back(dv);
                    else if (qual == "varying") ps.varyings.push_back(dv);
                    else if (qual == "uniform") ps.uniforms.push_back(dv);
                    else ps.globals.push_back(dv);
                }
            }
        }
    }

    // Scan expanded mainBody + helperCode for built-ins
    std::string combined = ps.helperCode + "\n" + ps.mainBody;
    if (combined.find("gl_FragCoord") != std::string::npos) ps.usesFragCoord = true;
    if (combined.find("gl_FrontColor") != std::string::npos ||
        combined.find("gl_Color") != std::string::npos) {
        ps.usesColor = true;
    }

    size_t tcPos = 0;
    while ((tcPos = combined.find("gl_TexCoord", tcPos)) != std::string::npos) {
        size_t br = combined.find('[', tcPos);
        if (br != std::string::npos && br < tcPos + 16) {
            size_t endBr = combined.find(']', br);
            if (endBr != std::string::npos) {
                int idxVal = std::atoi(Trim(combined.substr(br + 1, endBr - br - 1)).c_str());
                if (idxVal >= 0 && idxVal < 16) ps.usedTexCoords.insert(idxVal);
            }
        }
        tcPos += 11;
    }

    size_t fdPos = 0;
    while ((fdPos = combined.find("gl_FragData", fdPos)) != std::string::npos) {
        ps.usesFragData = true;
        size_t br = combined.find('[', fdPos);
        if (br != std::string::npos && br < fdPos + 16) {
            size_t endBr = combined.find(']', br);
            if (endBr != std::string::npos) {
                int idxVal = std::atoi(Trim(combined.substr(br + 1, endBr - br - 1)).c_str());
                if (idxVal >= 0 && idxVal < 4) {
                    ps.maxFragDataIndex = std::max<uint32_t>(ps.maxFragDataIndex, (uint32_t)idxVal);
                }
            }
        }
        fdPos += 11;
    }

    return ps;
}

bool ExtractCallArgs(const std::string& src, size_t openParenPos,
                     std::vector<std::string>& outArgs, size_t& outCloseParenPos) {
    if (openParenPos >= src.size() || src[openParenPos] != '(') return false;
    int depth = 0;
    size_t argStart = openParenPos + 1;
    for (size_t i = openParenPos; i < src.size(); i++) {
        char c = src[i];
        if (c == '(') depth++;
        else if (c == ')') {
            depth--;
            if (depth == 0) {
                std::string arg = Trim(src.substr(argStart, i - argStart));
                if (!arg.empty() || !outArgs.empty()) outArgs.push_back(arg);
                outCloseParenPos = i;
                return true;
            }
        } else if (c == ',' && depth == 1) {
            outArgs.push_back(Trim(src.substr(argStart, i - argStart)));
            argStart = i + 1;
        }
    }
    return false;
}

struct RewriteContext {
    ShaderStage stage;
    std::unordered_set<std::string> attrNames;
    std::unordered_set<std::string> varyingNames;
    std::unordered_set<std::string> uniformNames;
    std::unordered_set<std::string> samplerNames;
};

std::string RewriteCodeToMSL(const std::string& src, const RewriteContext& ctx, bool insideMain) {
    std::string out;
    out.reserve(src.size() * 2);

    const size_t n = src.size();
    size_t i = 0;
    while (i < n) {
        char c = src[i];
        bool afterDot = false;
        if (!out.empty()) {
            size_t k = out.size();
            while (k > 0 && std::isspace((unsigned char)out[k - 1])) k--;
            if (k > 0 && out[k - 1] == '.') afterDot = true;
        }

        if (IsIdentStart(c)) {
            size_t j = i;
            while (j < n && IsIdentChar(src[j])) j++;
            std::string id = src.substr(i, j - i);

            if (afterDot) {
                // Rewrite GLSL texture swizzles (.s/.t/.p/.q -> .x/.y/.z/.w), except on in/out/_vsU/_psU struct fields or calls.
                size_t k = out.size();
                while (k > 0 && std::isspace((unsigned char)out[k - 1])) k--;
                if (k > 0 && out[k - 1] == '.') k--;
                while (k > 0 && std::isspace((unsigned char)out[k - 1])) k--;
                size_t idEnd = k;
                while (k > 0 && IsIdentChar(out[k - 1])) k--;
                std::string prevId = out.substr(k, idEnd - k);

                size_t pAfter = j;
                while (pAfter < n && std::isspace((unsigned char)src[pAfter])) pAfter++;
                bool nextIsCall = (pAfter < n && src[pAfter] == '(');

                bool isStpqSwizzle = (!nextIsCall && id.size() >= 1 && id.size() <= 4 &&
                                      prevId != "in" && prevId != "out" && prevId != "_vsU" && prevId != "_psU");
                if (isStpqSwizzle) {
                    for (char ch : id) {
                        if (ch != 's' && ch != 't' && ch != 'p' && ch != 'q') {
                            isStpqSwizzle = false;
                            break;
                        }
                    }
                }
                if (isStpqSwizzle) {
                    for (char ch : id) {
                        if (ch == 's') out.push_back('x');
                        else if (ch == 't') out.push_back('y');
                        else if (ch == 'p') out.push_back('z');
                        else if (ch == 'q') out.push_back('w');
                    }
                } else {
                    out += id;
                }
                i = j;
                continue;
            }

            size_t p = j;
            while (p < n && std::isspace((unsigned char)src[p])) p++;
            bool isCall = (p < n && src[p] == '(');

            if (isCall && (id == "texture2D" || id == "texture2DLod" ||
                           id == "texture2DProj" || id == "texture2DGrad" ||
                           id == "texture2DGradARB")) {
                std::vector<std::string> args;
                size_t closePos = 0;
                if (ExtractCallArgs(src, p, args, closePos) && args.size() >= 2) {
                    std::string tex = Trim(args[0]);
                    std::string smp = tex + "_smp";
                    std::string uv = RewriteCodeToMSL(args[1], ctx, insideMain);
                    if (id == "texture2D") {
                        if (args.size() == 2) {
                            out += tex + ".sample(" + smp + ", " + uv + ")";
                        } else {
                            std::string b = RewriteCodeToMSL(args[2], ctx, insideMain);
                            out += tex + ".sample(" + smp + ", " + uv + ", bias(" + b + "))";
                        }
                    } else if (id == "texture2DLod" && args.size() >= 3) {
                        std::string lod = RewriteCodeToMSL(args[2], ctx, insideMain);
                        out += tex + ".sample(" + smp + ", " + uv + ", level(" + lod + "))";
                    } else if (id == "texture2DProj") {
                        out += "glsl_tex2DProj(" + tex + ", " + smp + ", " + uv + ")";
                    } else if ((id == "texture2DGrad" || id == "texture2DGradARB") && args.size() >= 4) {
                        std::string dx = RewriteCodeToMSL(args[2], ctx, insideMain);
                        std::string dy = RewriteCodeToMSL(args[3], ctx, insideMain);
                        out += tex + ".sample(" + smp + ", " + uv + ", gradient2d(" + dx + ", " + dy + "))";
                    }
                    i = closePos + 1;
                    continue;
                }
            }

            if (id == "gl_TexCoord") {
                size_t b = p;
                if (b < n && src[b] == '[') {
                    size_t endBr = src.find(']', b);
                    if (endBr != std::string::npos) {
                        std::string idxStr = Trim(src.substr(b + 1, endBr - b - 1));
                        out += (ctx.stage == ShaderStage::Vertex ? "out.gl_TexCoord" : "in.gl_TexCoord") + idxStr;
                        i = endBr + 1;
                        continue;
                    }
                }
            }

            if (id == "gl_FragData") {
                size_t b = p;
                if (b < n && src[b] == '[') {
                    size_t endBr = src.find(']', b);
                    if (endBr != std::string::npos) {
                        std::string idxStr = Trim(src.substr(b + 1, endBr - b - 1));
                        out += "out.color" + idxStr;
                        i = endBr + 1;
                        continue;
                    }
                }
            }

            if (id == "gl_Position") {
                out += "out.position";
            } else if (id == "gl_FrontColor") {
                out += "out.gl_Color";
            } else if (id == "gl_Color") {
                out += "in.gl_Color";
            } else if (id == "gl_FragColor") {
                out += "out.color0";
            } else if (id == "gl_FragCoord") {
                out += "_glFragCoord";
            } else if (id == "gl_FrontFacing") {
                out += "in_front_facing";
            } else if (id == "discard") {
                out += "discard_fragment()";
            } else if (insideMain && id == "return") {
                out += "return out";
            } else if (id == "vec2" || id == "vec3" || id == "vec4" ||
                       id == "ivec2" || id == "ivec3" || id == "ivec4" ||
                       id == "bvec2" || id == "bvec3" || id == "bvec4" ||
                       id == "mat2" || id == "mat3" || id == "mat4") {
                out += GLSLTypeToMSLValueType(id);
            } else if (id == "inversesqrt") {
                out += "rsqrt";
            } else if (id == "mod") {
                out += "glsl_mod";
            } else if (id == "atan") {
                out += "glsl_atan";
            } else if (id == "dFdx") {
                out += "dfdx";
            } else if (id == "dFdy") {
                out += "dfdy";
            } else if (id == "lessThan") {
                out += "glsl_lessThan";
            } else if (id == "lessThanEqual") {
                out += "glsl_lessThanEqual";
            } else if (id == "greaterThan") {
                out += "glsl_greaterThan";
            } else if (id == "greaterThanEqual") {
                out += "glsl_greaterThanEqual";
            } else if (id == "equal") {
                out += "glsl_equal";
            } else if (id == "notEqual") {
                out += "glsl_notEqual";
            } else if (id == "not") {
                out += "glsl_not";
            } else if (ctx.attrNames.count(id)) {
                out += "in." + id;
            } else if (ctx.varyingNames.count(id)) {
                out += (ctx.stage == ShaderStage::Vertex ? "out." : "in.") + id;
            } else if (ctx.uniformNames.count(id)) {
                out += (ctx.stage == ShaderStage::Vertex ? "_vsU." : "_psU.") + id;
            } else {
                out += id;
            }
            i = j;
        } else {
            out.push_back(c);
            i++;
        }
    }
    return out;
}

const char* kMSLPreamble = R"MSL(#include <metal_stdlib>
using namespace metal;

struct SysUniforms {
    float flipY;
    int alphaTestFunc;
    float alphaTestRef;
    float _pad0;
    float2 rtSize;
    float2 _pad1;
};

template <typename T>
inline T glsl_mod(T x, T y) { return x - y * floor(x / y); }
inline float2 glsl_mod(float2 x, float y) { return x - y * floor(x / y); }
inline float3 glsl_mod(float3 x, float y) { return x - y * floor(x / y); }
inline float4 glsl_mod(float4 x, float y) { return x - y * floor(x / y); }

template <typename T>
inline T glsl_atan(T y, T x) { return atan2(y, x); }
template <typename T>
inline T glsl_atan(T x) { return atan(x); }

template <typename T> inline auto glsl_lessThan(T a, T b) { return a < b; }
template <typename T> inline auto glsl_lessThanEqual(T a, T b) { return a <= b; }
template <typename T> inline auto glsl_greaterThan(T a, T b) { return a > b; }
template <typename T> inline auto glsl_greaterThanEqual(T a, T b) { return a >= b; }
template <typename T> inline auto glsl_equal(T a, T b) { return a == b; }
template <typename T> inline auto glsl_notEqual(T a, T b) { return a != b; }
template <typename T> inline T glsl_not(T a) { return !a; }

inline float4 glsl_tex2DProj(texture2d<float> tex, sampler smp, float3 uv) {
    return tex.sample(smp, uv.xy / uv.z);
}
inline float4 glsl_tex2DProj(texture2d<float> tex, sampler smp, float4 uv) {
    return tex.sample(smp, uv.xy / uv.w);
}
)MSL";

} // namespace

TranspiledProgram TranspileGLSLProgramToMSL(
    const std::string& vertexGLSL,
    const std::string& fragmentGLSL,
    const std::unordered_map<std::string, int>& explicitAttribLocations) {
    TranspiledProgram res;

    ParsedStage vs = ParseGLSLStage(vertexGLSL, ShaderStage::Vertex);
    ParsedStage fs = ParseGLSLStage(fragmentGLSL, ShaderStage::Fragment);

    res.numColorOutputs = fs.usesFragData ? std::max<uint32_t>(1, fs.maxFragDataIndex + 1) : 1;

    // 1. Attribute layout
    std::unordered_set<int> usedLocs;
    for (const auto& a : vs.attributes) {
        auto it = explicitAttribLocations.find(a.name);
        if (it != explicitAttribLocations.end() && it->second >= 0) {
            usedLocs.insert(it->second);
        }
    }
    int nextAutoLoc = 0;
    for (const auto& a : vs.attributes) {
        ReflectedAttribute ra;
        ra.name = a.name;
        ra.glslType = a.type;
        auto it = explicitAttribLocations.find(a.name);
        if (it != explicitAttribLocations.end() && it->second >= 0) {
            ra.location = it->second;
        } else {
            while (usedLocs.count(nextAutoLoc)) nextAutoLoc++;
            ra.location = nextAutoLoc++;
            usedLocs.insert(ra.location);
        }
        res.attributes.push_back(ra);
    }

    // 2. Varyings (union of VS and FS varyings + gl_TexCoord[k] + gl_Color)
    std::vector<DeclVar> mergedVaryings = vs.varyings;
    for (const auto& fv : fs.varyings) {
        bool found = false;
        for (const auto& vv : mergedVaryings) {
            if (vv.name == fv.name) { found = true; break; }
        }
        if (!found) mergedVaryings.push_back(fv);
    }
    std::set<int> allTexCoords = vs.usedTexCoords;
    allTexCoords.insert(fs.usedTexCoords.begin(), fs.usedTexCoords.end());
    bool hasColorVarying = vs.usesColor || fs.usesColor;

    // 3. Samplers and Uniforms
    std::unordered_map<std::string, int> samplerNameToIdx;
    auto getOrAddSampler = [&](const std::string& name) -> int {
        auto it = samplerNameToIdx.find(name);
        if (it != samplerNameToIdx.end()) return it->second;
        int idx = (int)res.samplers.size();
        samplerNameToIdx[name] = idx;
        ProgramSamplerBinding sb;
        sb.name = name;
        sb.boundTextureUnit = 0;
        res.samplers.push_back(sb);
        return idx;
    };

    std::vector<ReflectedUniform> vsUniforms, fsUniforms;
    int nextVSSamplerSlot = 0;
    int nextPSSamplerSlot = 0;

    auto layoutStageUniforms = [&](const ParsedStage& st, std::vector<ReflectedUniform>& outList,
                                   uint32_t& outBufSize, int& nextSamplerSlot) {
        uint32_t offset = 0;
        for (const auto& u : st.uniforms) {
            UniformType ut = ParseUniformType(u.type);
            if (ut == UniformType::Sampler2D) {
                for (uint32_t k = 0; k < u.arrayCount; k++) {
                    std::string sname = u.isArray ? (u.name + "[" + std::to_string(k) + "]") : u.name;
                    int sidx = getOrAddSampler(sname);
                    if (st.stage == ShaderStage::Vertex) {
                        res.samplers[sidx].vsSlot = nextSamplerSlot++;
                    } else {
                        res.samplers[sidx].psSlot = nextSamplerSlot++;
                    }
                    ReflectedUniform ru;
                    ru.name = sname;
                    ru.type = UniformType::Sampler2D;
                    ru.samplerSlot = (st.stage == ShaderStage::Vertex) ? res.samplers[sidx].vsSlot : res.samplers[sidx].psSlot;
                    ru.stage = st.stage;
                    outList.push_back(ru);
                }
                continue;
            }
            uint32_t sz = 0, al = 4;
            TypeSizeAlignMSL(ut, sz, al);
            offset = AlignUp(offset, al);
            uint32_t stride = AlignUp(sz, al);
            ReflectedUniform ru;
            ru.name = u.name;
            ru.type = ut;
            ru.arrayCount = u.arrayCount;
            ru.byteOffset = offset;
            ru.elemStride = stride;
            ru.stage = st.stage;
            outList.push_back(ru);
            offset += stride * u.arrayCount;
        }
        outBufSize = (offset > 0) ? AlignUp(offset, 16) : 0;
    };

    layoutStageUniforms(vs, vsUniforms, res.vsUniformBufferSize, nextVSSamplerSlot);
    layoutStageUniforms(fs, fsUniforms, res.psUniformBufferSize, nextPSSamplerSlot);

    auto addUniformLocations = [&](const std::vector<ReflectedUniform>& list, bool isVS) {
        for (const auto& ru : list) {
            if (ru.type == UniformType::Sampler2D) {
                int sidx = samplerNameToIdx[ru.name];
                auto it = res.uniformNameToLocation.find(ru.name);
                if (it == res.uniformNameToLocation.end()) {
                    int loc = (int)res.uniformLocations.size();
                    ProgramUniformLocation pul;
                    pul.isSampler = true;
                    pul.samplerIndex = sidx;
                    res.uniformLocations.push_back(pul);
                    res.uniformNameToLocation[ru.name] = loc;
                }
                continue;
            }
            for (uint32_t k = 0; k < ru.arrayCount; k++) {
                uint32_t byteOff = ru.byteOffset + k * ru.elemStride;
                uint32_t rem = ru.arrayCount - k;
                auto registerKey = [&](const std::string& key) {
                    auto it = res.uniformNameToLocation.find(key);
                    int loc;
                    if (it == res.uniformNameToLocation.end()) {
                        loc = (int)res.uniformLocations.size();
                        res.uniformLocations.push_back(ProgramUniformLocation{});
                        res.uniformNameToLocation[key] = loc;
                    } else {
                        loc = it->second;
                    }
                    auto& pul = res.uniformLocations[loc];
                    if (isVS) {
                        pul.hasVS = true;
                        pul.vsOffset = byteOff;
                        pul.vsType = ru.type;
                        pul.vsArrayRemaining = rem;
                        pul.vsStride = ru.elemStride;
                    } else {
                        pul.hasPS = true;
                        pul.psOffset = byteOff;
                        pul.psType = ru.type;
                        pul.psArrayRemaining = rem;
                        pul.psStride = ru.elemStride;
                    }
                };
                if (k == 0) registerKey(ru.name);
                if (ru.arrayCount > 1 || k == 0) {
                    registerKey(ru.name + "[" + std::to_string(k) + "]");
                }
            }
        }
    };
    addUniformLocations(vsUniforms, true);
    addUniformLocations(fsUniforms, false);

    // 4. Emit MSL
    std::ostringstream msl;
    msl << kMSLPreamble << "\n";

    std::unordered_set<std::string> emittedDefines;
    for (const auto& d : vs.defines) {
        if (emittedDefines.insert(d).second) msl << d << "\n";
    }
    for (const auto& d : fs.defines) {
        if (emittedDefines.insert(d).second) msl << d << "\n";
    }
    msl << "\n";

    // VSIn
    msl << "struct VSIn {\n";
    if (res.attributes.empty()) {
        msl << "    float4 _dummy [[attribute(0)]];\n";
    } else {
        for (const auto& a : res.attributes) {
            msl << "    " << GLSLTypeToMSLValueType(a.glslType) << " " << a.name
                << " [[attribute(" << a.location << ")]];\n";
        }
    }
    msl << "};\n\n";

    // VSOut / FSIn
    msl << "struct VSOut {\n";
    msl << "    float4 position [[position]];\n";
    for (const auto& v : mergedVaryings) {
        msl << "    " << GLSLTypeToMSLValueType(v.type) << " " << v.name << ";\n";
    }
    if (hasColorVarying) {
        msl << "    float4 gl_Color;\n";
    }
    for (int tc : allTexCoords) {
        msl << "    float4 gl_TexCoord" << tc << ";\n";
    }
    msl << "};\n\n";

    // FSOut
    msl << "struct FSOut {\n";
    for (uint32_t c = 0; c < res.numColorOutputs; c++) {
        msl << "    float4 color" << c << " [[color(" << c << ")]];\n";
    }
    msl << "};\n\n";

    // VSUniforms
    if (res.vsUniformBufferSize > 0) {
        msl << "struct VSUniforms {\n";
        for (const auto& u : vs.uniforms) {
            if (ParseUniformType(u.type) == UniformType::Sampler2D) continue;
            msl << "    " << GLSLTypeToMSLUniformFieldType(u.type) << " " << u.name;
            if (u.isArray) msl << "[" << u.arrayCount << "]";
            msl << ";\n";
        }
        msl << "};\n\n";
    }

    // PSUniforms
    if (res.psUniformBufferSize > 0) {
        msl << "struct PSUniforms {\n";
        for (const auto& u : fs.uniforms) {
            if (ParseUniformType(u.type) == UniformType::Sampler2D) continue;
            msl << "    " << GLSLTypeToMSLUniformFieldType(u.type) << " " << u.name;
            if (u.isArray) msl << "[" << u.arrayCount << "]";
            msl << ";\n";
        }
        msl << "};\n\n";
    }

    auto makeCtx = [&](const ParsedStage& st) -> RewriteContext {
        RewriteContext ctx;
        ctx.stage = st.stage;
        for (const auto& a : st.attributes) ctx.attrNames.insert(a.name);
        for (const auto& v : mergedVaryings) ctx.varyingNames.insert(v.name);
        for (const auto& u : st.uniforms) {
            if (ParseUniformType(u.type) == UniformType::Sampler2D) ctx.samplerNames.insert(u.name);
            else ctx.uniformNames.insert(u.name);
        }
        return ctx;
    };

    RewriteContext vsCtx = makeCtx(vs);
    RewriteContext fsCtx = makeCtx(fs);

    if (!vs.helperCode.empty()) {
        msl << RewriteCodeToMSL(vs.helperCode, vsCtx, false) << "\n";
    }
    if (!fs.helperCode.empty()) {
        msl << RewriteCodeToMSL(fs.helperCode, fsCtx, false) << "\n";
    }

    auto emitStageLocals = [&](const ParsedStage& st, const RewriteContext& ctx) {
        for (const auto& g : st.globals) {
            msl << "    ";
            if (g.qualifier == "const") msl << "const ";
            msl << GLSLTypeToMSLValueType(g.type) << " " << g.name;
            if (g.isArray) msl << "[" << g.arrayCount << "]";
            if (!g.initExpr.empty()) {
                msl << " = " << RewriteCodeToMSL(g.initExpr, ctx, false);
            } else {
                msl << " = {}";
            }
            msl << ";\n";
        }
    };

    // vertex_main
    msl << "vertex VSOut vertex_main(\n"
        << "    VSIn in [[stage_in]],\n"
        << "    constant SysUniforms& _sys [[buffer(29)]]";
    if (res.vsUniformBufferSize > 0) {
        msl << ",\n    constant VSUniforms& _vsU [[buffer(30)]]";
    }
    for (const auto& s : res.samplers) {
        if (s.vsSlot >= 0) {
            msl << ",\n    texture2d<float> " << s.name << " [[texture(" << s.vsSlot << ")]]"
                << ",\n    sampler " << s.name << "_smp [[sampler(" << s.vsSlot << ")]]";
        }
    }
    msl << ") {\n"
        << "    VSOut out = {};\n";
    emitStageLocals(vs, vsCtx);
    msl << RewriteCodeToMSL(vs.mainBody, vsCtx, true) << "\n"
        << "    out.position.y *= _sys.flipY;\n"
        << "    out.position.z = out.position.z * 0.5f + out.position.w * 0.5f;\n"
        << "    return out;\n"
        << "}\n\n";

    // fragment_main
    msl << "fragment FSOut fragment_main(\n"
        << "    VSOut in [[stage_in]],\n"
        << "    bool in_front_facing [[front_facing]],\n"
        << "    constant SysUniforms& _sys [[buffer(29)]]";
    if (res.psUniformBufferSize > 0) {
        msl << ",\n    constant PSUniforms& _psU [[buffer(30)]]";
    }
    for (const auto& s : res.samplers) {
        if (s.psSlot >= 0) {
            msl << ",\n    texture2d<float> " << s.name << " [[texture(" << s.psSlot << ")]]"
                << ",\n    sampler " << s.name << "_smp [[sampler(" << s.psSlot << ")]]";
        }
    }
    msl << ") {\n"
        << "    FSOut out = {};\n";
    if (fs.usesFragCoord) {
        msl << "    float4 _glFragCoord = float4(in.position.x, "
               "(_sys.flipY > 0.0f ? (_sys.rtSize.y - in.position.y) : in.position.y), "
               "in.position.z, in.position.w);\n";
    }
    emitStageLocals(fs, fsCtx);
    msl << RewriteCodeToMSL(fs.mainBody, fsCtx, true) << "\n"
        << "    if (_sys.alphaTestFunc != 0) {\n"
        << "        float _a = out.color0.a;\n"
        << "        float _r = _sys.alphaTestRef;\n"
        << "        bool _pass = true;\n"
        << "        if (_sys.alphaTestFunc == 0x0200) _pass = false;\n"
        << "        else if (_sys.alphaTestFunc == 0x0201) _pass = (_a < _r);\n"
        << "        else if (_sys.alphaTestFunc == 0x0202) _pass = (_a == _r);\n"
        << "        else if (_sys.alphaTestFunc == 0x0203) _pass = (_a <= _r);\n"
        << "        else if (_sys.alphaTestFunc == 0x0204) _pass = (_a > _r);\n"
        << "        else if (_sys.alphaTestFunc == 0x0205) _pass = (_a != _r);\n"
        << "        else if (_sys.alphaTestFunc == 0x0206) _pass = (_a >= _r);\n"
        << "        if (!_pass) discard_fragment();\n"
        << "    }\n"
        << "    return out;\n"
        << "}\n";

    res.mslSource = msl.str();
    res.success = true;
    return res;
}

} // namespace shank2_metal
