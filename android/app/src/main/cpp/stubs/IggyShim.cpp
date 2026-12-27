// ==============================================================================
// IggyShim.cpp - Runtime SWF Parser & Iggy Middleware Implementation
// When SCALEFORM_PROVIDES_IGGY_DRAW is defined, ALL Iggy API functions are
// provided by GFxIggyBridge.cpp instead. Only SaveUIScreenshot remains here.
// ==============================================================================

#include "IggyShim.h"
#include "IggyStubs.h"
#include <zlib.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <android/log.h>
#include <vector>
#include <cstdint>

#ifndef SCALEFORM_PROVIDES_IGGY_DRAW
// ---- Full Iggy shim (fallback when GFx SDK is not used) ----
#include "Common/UI/UIEnums.h"
extern int  g_pendingUIScene;
extern bool g_pendingUISceneSet;
#include <time.h>
#include <cstring>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <memory>
#include <cmath>
#include <algorithm>

#define LOG_TAG "MCLegacy"

static double GetCurrentTimeSeconds() {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec * 1e-9;
}

// FastName bidirectional map
static std::unordered_map<std::string, IggyName> g_strToFastName;
static std::unordered_map<IggyName, std::string> g_fastNameToStr;
static IggyName g_nextFastName = 1000;

static IggyName RegisterFastNameString(const std::string& str) {
    auto it = g_strToFastName.find(str);
    if (it != g_strToFastName.end()) return it->second;
    IggyName id = ++g_nextFastName;
    g_strToFastName[str] = id;
    g_fastNameToStr[id] = str;
    return id;
}

static std::string FastNameToString(IggyName id) {
    auto it = g_fastNameToStr.find(id);
    if (it != g_fastNameToStr.end()) return it->second;
    return "";
}

// Global AS3 External callback
static Iggy_AS3ExternalFunctionUTF16* g_as3ExternalCallback = nullptr;
static void* g_as3UserData = nullptr;

// Global Custom Draw callback (for 3D item/block slot rendering)
static Iggy_CustomDrawCallback* g_customDrawCallback = nullptr;
static void* g_customDrawUserData = nullptr;

// Set of unhandled methods already logged
static std::unordered_set<std::string> g_loggedUnhandledMethods;

// ------------------------------------------------------------------------------
// Bit-reading utility for SWF bit-packed fields (RECT, MATRIX)
// ------------------------------------------------------------------------------
struct SWFBitReader {
    const uint8_t* data;
    size_t size;
    size_t byte_idx;
    uint32_t bit_buf;
    int bit_count;

    SWFBitReader(const uint8_t* d, size_t sz, size_t start_byte = 0)
        : data(d), size(sz), byte_idx(start_byte), bit_buf(0), bit_count(0) {}

    uint32_t read_bits(int n) {
        if (n <= 0) return 0;
        while (bit_count < n) {
            if (byte_idx < size) {
                bit_buf = (bit_buf << 8) | data[byte_idx++];
            } else {
                bit_buf = (bit_buf << 8);
                byte_idx++;
            }
            bit_count += 8;
        }
        uint32_t val = (bit_buf >> (bit_count - n)) & ((1u << n) - 1u);
        bit_count -= n;
        return val;
    }

    int32_t read_sbits(int n) {
        if (n <= 0) return 0;
        uint32_t v = read_bits(n);
        if (v & (1u << (n - 1))) {
            return (int32_t)(v - (1u << n));
        }
        return (int32_t)v;
    }

    void align_byte() {
        bit_count = 0;
        bit_buf = 0;
    }
};

static void parseMatrix(const uint8_t* d, size_t sz, size_t& p, float& sx, float& sy, float& tx, float& ty) {
    if (p >= sz) return;
    SWFBitReader br(d, sz, p);
    uint32_t has_scale = br.read_bits(1);
    sx = 1.0f;
    sy = 1.0f;
    if (has_scale) {
        int n_scale = br.read_bits(5);
        sx = br.read_sbits(n_scale) / 65536.0f;
        sy = br.read_sbits(n_scale) / 65536.0f;
    }
    uint32_t has_rot = br.read_bits(1);
    if (has_rot) {
        int n_rot = br.read_bits(5);
        br.read_sbits(n_rot);
        br.read_sbits(n_rot);
    }
    int n_trans = br.read_bits(5);
    tx = br.read_sbits(n_trans) / 20.0f;
    ty = br.read_sbits(n_trans) / 20.0f;
    p = br.byte_idx;
}

// ------------------------------------------------------------------------------
// Runtime SWF Parser
// ------------------------------------------------------------------------------
static bool ParseSWFIntoPlayer(const uint8_t* rawData, size_t rawSize, Iggy* player) {
    if (!rawData || rawSize < 8 || !player) return false;

    char sig[4] = { (char)rawData[0], (char)rawData[1], (char)rawData[2], 0 };
    int version = (int)rawData[3];
    uint32_t uncompressedLen = *(const uint32_t*)(rawData + 4);

    std::vector<uint8_t> decompressed;
    const uint8_t* swfBytes = rawData;
    size_t swfLen = rawSize;

    if (strcmp(sig, "CWS") == 0) {
        decompressed.resize(uncompressedLen);
        memcpy(decompressed.data(), rawData, 8);
        decompressed[0] = 'F'; // Decompressed signature is FWS

        uLongf destLen = uncompressedLen - 8;
        int zResult = uncompress(decompressed.data() + 8, &destLen, rawData + 8, rawSize - 8);
        if (zResult != Z_OK) {
            __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, "[IGGY PARSE FAIL] zlib uncompress failed: %d", zResult);
            return false;
        }
        swfBytes = decompressed.data();
        swfLen = 8 + destLen;
    } else if (strcmp(sig, "FWS") != 0) {
        __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, "[IGGY PARSE FAIL] Unsupported SWF signature: %s", sig);
        return false;
    }

    // Read RECT
    const uint8_t* buf = swfBytes + 8;
    size_t bufLen = swfLen - 8;
    if (bufLen < 5) return false;

    int nbits = buf[0] >> 3;
    SWFBitReader rectBr(buf, bufLen, 0);
    rectBr.read_bits(5); // skip nbits
    int32_t xmin = rectBr.read_sbits(nbits);
    int32_t xmax = rectBr.read_sbits(nbits);
    int32_t ymin = rectBr.read_sbits(nbits);
    int32_t ymax = rectBr.read_sbits(nbits);

    float stageWidth = (xmax - xmin) / 20.0f;
    float stageHeight = (ymax - ymin) / 20.0f;

    size_t tagOffset = (5 + 4 * nbits + 7) / 8;
    if (tagOffset + 4 > bufLen) return false;

    float fps = (float)buf[tagOffset + 1];
    uint16_t frameCount = *(const uint16_t*)(buf + tagOffset + 2);
    tagOffset += 4;

    player->properties.movie_width_in_pixels = (S32)stageWidth;
    player->properties.movie_height_in_pixels = (S32)stageHeight;
    player->properties.movie_frame_rate_current_in_fps = fps > 0.0f ? fps : 60.0f;
    player->properties.movie_frame_rate_from_file_in_fps = fps > 0.0f ? fps : 60.0f;
    player->properties.swf_major_version_number = version;
    player->frameDurationSeconds = (fps > 0.0f) ? (1.0 / (double)fps) : (1.0 / 60.0);
    player->lastTickTimeSeconds = 0.0;
    player->needsInitialTick = true;
    player->animationEndCalled = false;

    // Create Root DisplayObject
    player->rootObject = std::make_shared<IggyDisplayObject>();
    player->rootObject->name = "root";
    player->rootObject->width = stageWidth;
    player->rootObject->height = stageHeight;
    player->rootObject->visible = true;
    player->rootObject->alpha = 1.0f;

    // Parse SWF tags
    size_t i = tagOffset;
    while (i + 2 <= bufLen) {
        uint16_t hdr = *(const uint16_t*)(buf + i);
        i += 2;
        uint32_t ttype = hdr >> 6;
        uint32_t tlen = hdr & 0x3F;
        if (tlen == 0x3F) {
            if (i + 4 > bufLen) break;
            tlen = *(const uint32_t*)(buf + i);
            i += 4;
        }
        if (i + tlen > bufLen) break;
        const uint8_t* tdata = buf + i;
        i += tlen;

        if (ttype == 0) { // End
            break;
        } else if (ttype == 76) { // SymbolClass
            if (tlen >= 2) {
                uint16_t numSyms = *(const uint16_t*)tdata;
                size_t p = 2;
                for (uint16_t s = 0; s < numSyms && p + 2 < tlen; s++) {
                    uint16_t sid = *(const uint16_t*)(tdata + p);
                    p += 2;
                    std::string symName;
                    while (p < tlen && tdata[p] != 0) {
                        symName.push_back((char)tdata[p++]);
                    }
                    if (p < tlen && tdata[p] == 0) p++;
                    if (sid == 0 && player->documentClass.empty()) {
                        player->documentClass = symName;
                    }
                }
            }
        } else if (ttype == 2 || ttype == 22 || ttype == 32 || ttype == 83) { // DefineShape, DefineShape2, DefineShape3, DefineShape4
            if (tlen >= 4) {
                uint16_t shapeId = *(const uint16_t*)tdata;
                SWFBitReader sbr(tdata, tlen, 2);
                int nbits = sbr.read_bits(5);
                int32_t xmin = sbr.read_sbits(nbits);
                int32_t xmax = sbr.read_sbits(nbits);
                int32_t ymin = sbr.read_sbits(nbits);
                int32_t ymax = sbr.read_sbits(nbits);
                float sw = (xmax - xmin) / 20.0f;
                float sh = (ymax - ymin) / 20.0f;
                auto sym = std::make_shared<IggySymbol>();
                sym->id = shapeId;
                sym->type = IggySymbolType::Shape;
                sym->width = (sw > 0.0f) ? sw : 100.0f;
                sym->height = (sh > 0.0f) ? sh : 100.0f;
                IggyShapeRecord rec;
                rec.x0 = (float)xmin / 20.0f;
                rec.y0 = (float)ymin / 20.0f;
                rec.x1 = (float)xmax / 20.0f;
                rec.y1 = (float)ymax / 20.0f;
                rec.fillColor = 0xFF353535;
                rec.lineColor = 0xFF707070;
                rec.isFill = true;
                sym->shapes.push_back(rec);
                player->symbols[shapeId] = sym;
                player->statsShapes++;
            }
        } else if (ttype == 6 || ttype == 21 || ttype == 35 || ttype == 20 || ttype == 36) { // DefineBits, DefineBitsJPEG2/3, DefineBitsLossless/2
            if (tlen >= 2) {
                uint16_t bitmapId = *(const uint16_t*)tdata;
                auto sym = std::make_shared<IggySymbol>();
                sym->id = bitmapId;
                sym->type = IggySymbolType::Bitmap;

                int w = 0, h = 0, comp = 0;
                unsigned char* img = nullptr;

                if (ttype == 21 && tlen > 2) { // DefineBitsJPEG2
                    img = stbi_load_from_memory(tdata + 2, (int)(tlen - 2), &w, &h, &comp, 4);
                } else if (ttype == 35 && tlen > 6) { // DefineBitsJPEG3
                    // [FIX] Use memcpy to avoid undefined behaviour from unaligned pointer read
                    // on strict-alignment toolchains (UBSAN will trap the original cast).
                    uint32_t alphaOffset;
                    memcpy(&alphaOffset, tdata + 2, sizeof(alphaOffset));
                    if (6 + alphaOffset <= tlen) {
                        img = stbi_load_from_memory(tdata + 6, (int)alphaOffset, &w, &h, &comp, 4);
                        if (img && w > 0 && h > 0) {
                            size_t alphaLen = tlen - (6 + alphaOffset);
                            std::vector<uint8_t> alphaBuf(w * h);
                            uLongf destLen = (uLongf)(w * h);
                            if (uncompress(alphaBuf.data(), &destLen, tdata + 6 + alphaOffset, (uLong)alphaLen) == Z_OK) {
                                for (int pIdx = 0; pIdx < w * h && pIdx < (int)destLen; ++pIdx) {
                                    img[pIdx * 4 + 3] = alphaBuf[pIdx];
                                }
                            }
                        }
                    }
                } else if ((ttype == 20 || ttype == 36) && tlen > 7) { // DefineBitsLossless / DefineBitsLossless2
                    uint8_t format = tdata[2];
                    uint16_t bw = *(const uint16_t*)(tdata + 3);
                    uint16_t bh = *(const uint16_t*)(tdata + 5);
                    w = (int)bw;
                    h = (int)bh;
                    if (w > 0 && h > 0) {
                        if (format == 5) { // 32-bit ARGB
                            size_t srcOffset = 7;
                            size_t srcLen = tlen - srcOffset;
                            std::vector<uint8_t> decomp(w * h * 4);
                            uLongf destLen = (uLongf)decomp.size();
                            if (uncompress(decomp.data(), &destLen, tdata + srcOffset, (uLong)srcLen) == Z_OK) {
                                img = (unsigned char*)malloc(w * h * 4);
                                for (int pIdx = 0; pIdx < w * h; ++pIdx) {
                                    uint8_t a = (ttype == 36) ? decomp[pIdx * 4 + 0] : 255;
                                    uint8_t r = decomp[pIdx * 4 + 1];
                                    uint8_t g = decomp[pIdx * 4 + 2];
                                    uint8_t b = decomp[pIdx * 4 + 3];
                                    img[pIdx * 4 + 0] = r;
                                    img[pIdx * 4 + 1] = g;
                                    img[pIdx * 4 + 2] = b;
                                    img[pIdx * 4 + 3] = a;
                                }
                            }
                        } else if (format == 3) { // 8-bit palette
                            uint8_t colorTableSize = tdata[7];
                            int numColors = (int)colorTableSize + 1;
                            size_t paletteBytes = (size_t)numColors * (ttype == 36 ? 4 : 3);
                            int rowSize = (w + 3) & ~3;
                            size_t expectedDecomp = paletteBytes + (size_t)rowSize * h;
                            std::vector<uint8_t> decomp(expectedDecomp);
                            uLongf destLen = (uLongf)decomp.size();
                            if (uncompress(decomp.data(), &destLen, tdata + 8, (uLong)(tlen - 8)) == Z_OK) {
                                img = (unsigned char*)malloc(w * h * 4);
                                const uint8_t* pal = decomp.data();
                                const uint8_t* pix = decomp.data() + paletteBytes;
                                for (int y = 0; y < h; ++y) {
                                    for (int x = 0; x < w; ++x) {
                                        uint8_t idx = pix[y * rowSize + x];
                                        int dstIdx = (y * w + x) * 4;
                                        if (idx < numColors) {
                                            if (ttype == 36) {
                                                img[dstIdx + 0] = pal[idx * 4 + 0];
                                                img[dstIdx + 1] = pal[idx * 4 + 1];
                                                img[dstIdx + 2] = pal[idx * 4 + 2];
                                                img[dstIdx + 3] = pal[idx * 4 + 3];
                                            } else {
                                                img[dstIdx + 0] = pal[idx * 3 + 0];
                                                img[dstIdx + 1] = pal[idx * 3 + 1];
                                                img[dstIdx + 2] = pal[idx * 3 + 2];
                                                img[dstIdx + 3] = 255;
                                            }
                                        } else {
                                            memset(&img[dstIdx], 0, 4);
                                        }
                                    }
                                }
                            }
                        }
                    }
                }

                if (img && w > 0 && h > 0) {
                    GLuint tex = 0;
                    glGenTextures(1, &tex);
                    glBindTexture(GL_TEXTURE_2D, tex);
                    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, img);
                    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
                    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
                    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
                    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
                    glBindTexture(GL_TEXTURE_2D, 0);
                    stbi_image_free(img);

                    sym->textureId = tex;
                    sym->width = (float)w;
                    sym->height = (float)h;
                }

                player->symbols[bitmapId] = sym;
                player->statsBitmaps++;
            }
        } else if (ttype == 10 || ttype == 48 || ttype == 75) { // DefineFont, DefineFont2, DefineFont3
            if (tlen >= 2) {
                uint16_t fontId = *(const uint16_t*)tdata;
                auto sym = std::make_shared<IggySymbol>();
                sym->id = fontId;
                sym->type = IggySymbolType::Font;
                player->symbols[fontId] = sym;
            }
        } else if (ttype == 11 || ttype == 33 || ttype == 37) { // DefineText, DefineText2, DefineEditText
            if (tlen >= 2) {
                uint16_t textId = *(const uint16_t*)tdata;
                auto sym = std::make_shared<IggySymbol>();
                sym->id = textId;
                sym->type = IggySymbolType::Text;
                player->symbols[textId] = sym;
                player->statsTexts++;
            }
        } else if (ttype == 7 || ttype == 34) { // DefineButton, DefineButton2
            if (tlen >= 2) {
                uint16_t buttonId = *(const uint16_t*)tdata;
                auto sym = std::make_shared<IggySymbol>();
                sym->id = buttonId;
                sym->type = IggySymbolType::Button;
                player->symbols[buttonId] = sym;
                player->statsButtons++;
            }
        } else if (ttype == 39) { // DefineSprite
            if (tlen >= 2) {
                uint16_t spriteId = *(const uint16_t*)tdata;
                auto sym = std::make_shared<IggySymbol>();
                sym->id = spriteId;
                sym->type = IggySymbolType::Sprite;
                player->symbols[spriteId] = sym;
            }
        } else if (ttype == 43) { // FrameLabel
            std::string label;
            size_t p = 0;
            while (p < tlen && tdata[p] != 0) {
                label.push_back((char)tdata[p++]);
            }
            if (!label.empty()) {
                player->frameLabels.push_back(label);
            }
        } else if (ttype == 26) { // PlaceObject2
            if (tlen >= 3) {
                uint8_t flags = tdata[0];
                uint16_t depth = *(const uint16_t*)(tdata + 1);
                size_t p = 3;
                uint16_t characterId = 0;
                if (flags & 0x02) {
                    if (p + 2 <= tlen) {
                        characterId = *(const uint16_t*)(tdata + p);
                        p += 2;
                    }
                }
                float sx = 1.0f, sy = 1.0f, tx = 0.0f, ty = 0.0f;
                if (flags & 0x04) { parseMatrix(tdata, tlen, p, sx, sy, tx, ty); }
                if (flags & 0x08) {
                    if (p < tlen) {
                        SWFBitReader cxbr(tdata, tlen, p);
                        uint32_t has_add = cxbr.read_bits(1);
                        uint32_t has_mult = cxbr.read_bits(1);
                        int n_bits = cxbr.read_bits(4);
                        if (has_mult) { cxbr.read_sbits(n_bits); cxbr.read_sbits(n_bits); cxbr.read_sbits(n_bits); cxbr.read_sbits(n_bits); }
                        if (has_add)  { cxbr.read_sbits(n_bits); cxbr.read_sbits(n_bits); cxbr.read_sbits(n_bits); cxbr.read_sbits(n_bits); }
                        p = cxbr.byte_idx;
                    }
                }
                if (flags & 0x10) { p += 2; }
                std::string instName;
                if (flags & 0x20) {
                    while (p < tlen && tdata[p] != 0) {
                        instName.push_back((char)tdata[p++]);
                    }
                }
                if (instName.empty() && characterId != 0) {
                    char autoName[32];
                    snprintf(autoName, sizeof(autoName), "char_%u_d%u", characterId, depth);
                    instName = autoName;
                }
                if (!instName.empty()) {
                    auto obj = std::make_shared<IggyDisplayObject>();
                    obj->name = instName;
                    obj->depth = depth;
                    obj->characterId = characterId;
                    auto itSym = player->symbols.find(characterId);
                    if (itSym != player->symbols.end()) {
                        obj->symbol = itSym->second;
                    }
                    obj->x = tx;
                    obj->y = ty;
                    obj->scaleX = sx;
                    obj->scaleY = sy;
                    if (obj->symbol && obj->symbol->width > 0.0f) {
                        obj->width = obj->symbol->width * sx;
                        obj->height = obj->symbol->height * sy;
                    } else {
                        obj->width = (instName == "iggy_Splash") ? 250.0f : 100.0f * sx;
                        obj->height = (instName == "iggy_Splash") ? 40.0f : 30.0f * sy;
                    }
                    obj->visible = true;
                    obj->alpha = 1.0f;
                    player->displayObjects[instName] = obj;
                    player->rootObject->children[instName] = obj;
                }
            }
        } else if (ttype == 70) { // PlaceObject3
            if (tlen >= 4) {
                uint8_t flags1 = tdata[0];
                uint8_t flags2 = tdata[1];
                uint16_t depth = *(const uint16_t*)(tdata + 2);
                size_t p = 4;
                std::string className;
                if (flags2 & 0x08) { // HasClassName
                    while (p < tlen && tdata[p] != 0) {
                        className.push_back((char)tdata[p++]);
                    }
                    if (p < tlen && tdata[p] == 0) p++;
                }
                uint16_t characterId = 0;
                if (flags1 & 0x02) {
                    if (p + 2 <= tlen) {
                        characterId = *(const uint16_t*)(tdata + p);
                        p += 2;
                    }
                }
                float sx = 1.0f, sy = 1.0f, tx = 0.0f, ty = 0.0f;
                if (flags1 & 0x04) { parseMatrix(tdata, tlen, p, sx, sy, tx, ty); }
                if (flags1 & 0x08) {
                    if (p < tlen) {
                        SWFBitReader cxbr(tdata, tlen, p);
                        uint32_t has_add = cxbr.read_bits(1);
                        uint32_t has_mult = cxbr.read_bits(1);
                        int n_bits = cxbr.read_bits(4);
                        if (has_mult) { cxbr.read_sbits(n_bits); cxbr.read_sbits(n_bits); cxbr.read_sbits(n_bits); cxbr.read_sbits(n_bits); }
                        if (has_add)  { cxbr.read_sbits(n_bits); cxbr.read_sbits(n_bits); cxbr.read_sbits(n_bits); cxbr.read_sbits(n_bits); }
                        p = cxbr.byte_idx;
                    }
                }
                if (flags1 & 0x10) { p += 2; }
                std::string instName;
                if (flags1 & 0x20) {
                    while (p < tlen && tdata[p] != 0) {
                        instName.push_back((char)tdata[p++]);
                    }
                }
                if (instName.empty() && characterId != 0) {
                    char autoName[32];
                    snprintf(autoName, sizeof(autoName), "char_%u_d%u", characterId, depth);
                    instName = autoName;
                }
                if (!instName.empty()) {
                    auto obj = std::make_shared<IggyDisplayObject>();
                    obj->name = instName;
                    obj->className = className;
                    obj->depth = depth;
                    obj->characterId = characterId;
                    auto itSym = player->symbols.find(characterId);
                    if (itSym != player->symbols.end()) {
                        obj->symbol = itSym->second;
                    }
                    obj->x = tx;
                    obj->y = ty;
                    obj->scaleX = sx;
                    obj->scaleY = sy;
                    if (obj->symbol && obj->symbol->width > 0.0f) {
                        obj->width = obj->symbol->width * sx;
                        obj->height = obj->symbol->height * sy;
                    } else if (className == "fourj.Buttons.FJ_MenuButton_Normal") {
                        float defaultW = (player->properties.movie_width_in_pixels >= 1920) ? 674.0f : 400.0f;
                        float defaultH = (player->properties.movie_width_in_pixels >= 1920) ? 54.0f : 40.0f;
                        obj->width = defaultW * sx;
                        obj->height = defaultH * sy;
                    } else if (className == "fourj.FJ_Timer") {
                        obj->width = 50.0f;
                        obj->height = 50.0f;
                    } else if (className.find("FJ_PanelRecessFade") != std::string::npos ||
                               className.find("FJ_PanelRecess") != std::string::npos) {
                        obj->width = 40.0f * sx;
                        obj->height = 40.0f * sy;
                    } else if (className.find("FJ_Panel9Grid") != std::string::npos ||
                               className.find("FJ_Panel") != std::string::npos) {
                        obj->width = 96.0f * sx;
                        obj->height = 100.0f * sy;
                    } else if (className.find("ButtonList") != std::string::npos ||
                               className.find("listClasses") != std::string::npos) {
                        obj->width = (player->properties.movie_width_in_pixels >= 1920) ? 680.0f : 410.0f;
                        obj->height = (player->properties.movie_width_in_pixels >= 1920) ? 480.0f : 320.0f;
                    } else if (className.find("Label") != std::string::npos) {
                        obj->width = (player->properties.movie_width_in_pixels >= 1920 ? 200.0f : 140.0f) * sx;
                        obj->height = (player->properties.movie_width_in_pixels >= 1920 ? 40.0f : 30.0f) * sy;
                    } else {
                        obj->width = 100.0f * sx;
                        obj->height = 30.0f * sy;
                    }
                    obj->alpha = 1.0f;

                    // Tooltip items start hidden by default until SetToolTip is called
                    if (className == "fourj.Tooltips.FJ_ToolTip_Normal" ||
                        instName.find("Button_") == 0 || instName == "Button_Select") {
                        obj->visible = false;
                    } else {
                        obj->visible = true;
                    }

                    bool isPauseMenu = (player->documentClass.find("Pause") != std::string::npos ||
                                        player->swfName.find("Pause") != std::string::npos);

                    // MainMenu / PauseMenu buttons default state machine & fallback labels
                    if (instName == "Button1") {
                        obj->buttonId = 0;
                        obj->isSelected = true;
                        obj->currentLabel = "Active_Selected";
                        player->focusedButtonIndex = 0;
                        obj->label = isPauseMenu ? L"Wznow gre" : L"Graj w gre";
                    } else if (instName == "Button2") {
                        obj->buttonId = 1;
                        obj->currentLabel = "Active_Unselected";
                        obj->label = isPauseMenu ? L"Pomoc i opcje" : L"Tabele wynikow";
                    } else if (instName == "Button3") {
                        obj->buttonId = 2;
                        obj->currentLabel = "Active_Unselected";
                        obj->label = isPauseMenu ? L"Tabele wynikow" : L"Osiagniecia";
                    } else if (instName == "Button4") {
                        obj->buttonId = 3;
                        obj->currentLabel = "Active_Unselected";
                        obj->label = isPauseMenu ? L"Osiagniecia" : L"Pomoc i opcje";
                    } else if (instName == "Button5") {
                        obj->buttonId = 4;
                        obj->currentLabel = "Active_Unselected";
                        obj->label = isPauseMenu ? L"Wylacz autozapis" : L"Wyjdz z gry";
                    } else if (instName == "Button6") {
                        obj->buttonId = 5;
                        obj->currentLabel = "Active_Unselected";
                        if (isPauseMenu) {
                            obj->label = L"Wyjdz z gry";
                        } else {
                            // User request: remove Microsoft Store / Sklep tab completely from MainMenu
                            obj->visible = false;
                            obj->enabled = false;
                        }
                    } else if (instName == "SavesListTitle") {
                        obj->label = L"Rozpocznij gre";
                    } else if (instName == "JoinListTitle") {
                        obj->label = L"Dolacz do gry";
                    } else if (instName == "NoGames") {
                        obj->label = L"Nie znaleziono gier";
                    } else if (instName == "Respawn") {
                        obj->buttonId = 0;
                        obj->isSelected = true;
                        obj->currentLabel = "Active_Selected";
                        player->focusedButtonIndex = 0;
                        obj->label = L"Odrodzenie";
                    } else if (instName == "ExitGame" && (player->documentClass.find("Death") != std::string::npos || player->swfName.find("Death") != std::string::npos)) {
                        obj->buttonId = 1;
                        obj->currentLabel = "Active_Unselected";
                        obj->label = L"Wyjdz z gry";
                    } else if (instName == "Title" && (player->documentClass.find("Death") != std::string::npos || player->swfName.find("Death") != std::string::npos)) {
                        obj->label = L"Nie zyjesz!";
                    }

                    player->displayObjects[instName] = obj;
                    player->rootObject->children[instName] = obj;
                }
            }
        }
    }

    __android_log_print(ANDROID_LOG_INFO, LOG_TAG,
        "[SWFSTATS] movie=%s doc=%s shapes=%d texts=%d bitmaps=%d buttons=%d symbols=%zu",
        player->swfName.c_str(), player->documentClass.c_str(),
        player->statsShapes, player->statsTexts, player->statsBitmaps, player->statsButtons,
        player->symbols.size());

    return true;
}

// ------------------------------------------------------------------------------
// Iggy C API Implementation
// ------------------------------------------------------------------------------

RADEXPFUNC void RADEXPLINK IggyInit(IggyAllocator *allocator) {
    __android_log_print(ANDROID_LOG_INFO, LOG_TAG, "[IGGY CALL] IggyInit(%p)", allocator);
}

RADEXPFUNC void RADEXPLINK IggyShutdown(void) {
    __android_log_print(ANDROID_LOG_INFO, LOG_TAG, "[IGGY CALL] IggyShutdown()");
}

RADEXPFUNC void RADEXPLINK IggyConfigureBool(IggyConfigureBoolName prop, rrbool value) {}

// Register the gdraw GLES3 renderer with Iggy — called from main.cpp InitGDraw()
// Stored globally so IggyPlayerDraw can use it for actual Flash rendering
static GDrawFunctions* g_iggyGDrawFunctions = nullptr;
RADEXPFUNC void RADEXPLINK IggySetGDraw(GDrawFunctions* gdraw) {
    g_iggyGDrawFunctions = gdraw;
    __android_log_print(ANDROID_LOG_INFO, LOG_TAG, "[IGGY] IggySetGDraw(%p) — gdraw GLES3 renderer registered", gdraw);
}

RADEXPFUNC Iggy * RADEXPLINK IggyPlayerCreateFromMemory(void const *data, U32 data_size_in_bytes, IggyPlayerConfig *config) {
    if (!data || data_size_in_bytes == 0) {
        __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, "[IGGY CALL FAIL] IggyPlayerCreateFromMemory: NULL or empty buffer");
        return nullptr;
    }

    char sig[4] = { ((const char*)data)[0], ((const char*)data)[1], ((const char*)data)[2], 0 };
    int ver = (int)((const uint8_t*)data)[3];

    Iggy* player = new Iggy();
    if (!ParseSWFIntoPlayer((const uint8_t*)data, (size_t)data_size_in_bytes, player)) {
        __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, "[IGGY CALL FAIL] IggyPlayerCreateFromMemory: failed to parse SWF");
        delete player;
        return nullptr;
    }

    player->rootPath.f = player;
    player->rootPath.parent = nullptr;
    player->rootPath.name = 0;
    player->rootPath.ref = (void*)player->rootObject.get();
    player->rootPath.index = 0;
    player->rootPath.type = 0;

    if (player->swfName.empty()) {
        if (player->documentClass.find("Crafting") != std::string::npos) player->swfName = "CraftingMenu";
        else if (player->documentClass.find("Inventory") != std::string::npos) player->swfName = "InventoryMenu";
        else if (player->documentClass.find("Pause") != std::string::npos) player->swfName = "PauseMenu";
        else if (player->documentClass.find("Logo") != std::string::npos) player->swfName = "Logo";
        else if (player->documentClass.find("MainMenu") != std::string::npos) player->swfName = "MainMenu";
        else if (player->documentClass.find("Container") != std::string::npos || player->documentClass.find("Chest") != std::string::npos) player->swfName = "ContainerMenu";
        else if (player->documentClass.find("CreateWorld") != std::string::npos) player->swfName = "CreateWorldMenu";
        else if (player->documentClass.find("Progress") != std::string::npos) player->swfName = "FullscreenProgress";
        else if (player->documentClass.find("SaveMessage") != std::string::npos) player->swfName = "SaveMessage";
        else if (player->documentClass.find("DeathMenu") != std::string::npos) player->swfName = "DeathMenu";
        else if (player->documentClass.find("Panorama") != std::string::npos) player->swfName = "Panorama";
        else player->swfName = player->documentClass;
    }

    __android_log_print(ANDROID_LOG_INFO, LOG_TAG,
        "[IGGY SCENE OK] IggyPlayerCreateFromMemory -> %p (sig: %s, ver: %d, doc: %s, swf: %s, %dx%d, objects: %zu, labels: %zu)",
        player, sig, ver, player->documentClass.c_str(), player->swfName.c_str(),
        player->properties.movie_width_in_pixels, player->properties.movie_height_in_pixels,
        player->displayObjects.size(), player->frameLabels.size());

    return player;
}

RADEXPFUNC IggyLibrary RADEXPLINK IggyLibraryCreateFromMemoryUTF16(IggyUTF16 const *url_utf16_null_terminated, void const *data, U32 data_size_in_bytes, IggyPlayerConfig *config) {
    std::wstring wUrl;
    if (url_utf16_null_terminated) {
        wUrl = (const wchar_t*)url_utf16_null_terminated;
    }
    __android_log_print(ANDROID_LOG_INFO, LOG_TAG, "[IGGY LIB OK] IggyLibraryCreateFromMemoryUTF16(%ls, %u bytes) -> handle 1", wUrl.c_str(), data_size_in_bytes);
    return (IggyLibrary)1;
}

RADEXPFUNC IggyLibrary RADEXPLINK IggyLibraryCreateFromMemory(char const *url_utf8_null_terminated, void const *data, U32 data_size_in_bytes, IggyPlayerConfig *config) {
    __android_log_print(ANDROID_LOG_INFO, LOG_TAG, "[IGGY LIB OK] IggyLibraryCreateFromMemory(%s, %u bytes) -> handle 1", url_utf8_null_terminated ? url_utf8_null_terminated : "", data_size_in_bytes);
    return (IggyLibrary)1;
}

RADEXPFUNC void RADEXPLINK IggyPlayerDestroy(Iggy *player) {
    if (player) {
        __android_log_print(ANDROID_LOG_INFO, LOG_TAG, "[IGGY CALL] IggyPlayerDestroy(%p, doc: %s)", player, player->documentClass.c_str());
        delete player;
    }
}

RADEXPFUNC void RADEXPLINK IggyLibraryDestroy(IggyLibrary lib) {
    __android_log_print(ANDROID_LOG_INFO, LOG_TAG, "[IGGY CALL] IggyLibraryDestroy(%d)", (int)lib);
}

RADEXPFUNC void RADEXPLINK IggySetWarningCallback(Iggy_WarningFunction *error, void *user_callback_data) {}
RADEXPFUNC void RADEXPLINK IggySetTraceCallbackUTF8(Iggy_TraceFunctionUTF8 *trace_utf8, void *user_callback_data) {}

RADEXPFUNC IggyProperties * RADEXPLINK IggyPlayerProperties(Iggy *player) {
    if (!player) {
        static IggyProperties dummy = { 1280, 720, 60.0f, 60.0f, 0, 9, 0.0, 0.0, 0.0 };
        return &dummy;
    }
    return &player->properties;
}

RADEXPFUNC void * RADEXPLINK IggyPlayerGetUserdata(Iggy *player) {
    return player ? player->userdata : nullptr;
}

RADEXPFUNC void RADEXPLINK IggyPlayerSetUserdata(Iggy *player, void *userdata) {
    if (player) player->userdata = userdata;
}

RADEXPFUNC void RADEXPLINK IggyPlayerInitializeAndTickRS(Iggy *player) {
    if (player) {
        player->properties.frames_passed++;
        player->properties.time_passed_in_seconds += player->frameDurationSeconds;
        player->lastTickTimeSeconds = GetCurrentTimeSeconds();
        player->needsInitialTick = true;
    }
}

RADEXPFUNC rrbool RADEXPLINK IggyPlayerReadyToTick(Iggy *player) {
    if (!player) return 0;
    if (player->needsInitialTick) {
        return 1;
    }
    double now = GetCurrentTimeSeconds();
    if (now - player->lastTickTimeSeconds >= player->frameDurationSeconds * 0.9) {
        return 1;
    }
    return 0;
}

RADEXPFUNC void RADEXPLINK IggyPlayerTickRS(Iggy *player) {
    if (!player) return;
    double now = GetCurrentTimeSeconds();
    player->needsInitialTick = false;
    player->properties.frames_passed++;
    player->properties.seconds_since_last_tick = (now > player->lastTickTimeSeconds) ? (now - player->lastTickTimeSeconds) : player->frameDurationSeconds;
    player->properties.time_passed_in_seconds += player->frameDurationSeconds;
    player->lastTickTimeSeconds = now;

    if (player->documentClass == "fourj.documents.Intro" && player->properties.frames_passed >= 180 && !player->animationEndCalled) {
        player->animationEndCalled = true;
        if (g_as3ExternalCallback) {
            IggyExternalFunctionCallUTF16 call;
            memset(&call, 0, sizeof(call));
            const wchar_t fnName[] = L"handleAnimationEnd";
            call.function_name.string = (IggyUTF16*)fnName;
            call.function_name.length = (S32)wcslen(fnName);
            call.num_arguments = 0;
            g_as3ExternalCallback(g_as3UserData, player, &call);
        }
    }
}

RADEXPFUNC void RADEXPLINK IggyPlayerSetDisplaySize(Iggy *f, S32 w, S32 h) {
    if (f) {
        f->displayWidth = w;
        f->displayHeight = h;
    }
}

#include "IggyStubs.h"

static std::string WStringToCleanAscii(const std::wstring& wstr) {
    std::string out;
    out.reserve(wstr.length());
    bool inTag = false;
    for (wchar_t wc : wstr) {
        if (wc == L'<') { inTag = true; continue; }
        if (wc == L'>') { inTag = false; continue; }
        if (inTag) continue;

        switch (wc) {
            case L'ą': case L'á': case L'à': case L'â': case L'ä': case L'ã': out.push_back('a'); break;
            case L'Ą': case L'Á': case L'À': case L'Â': case L'Ä': case L'Ã': out.push_back('A'); break;
            case L'ć': case L'č': case L'ç': out.push_back('c'); break;
            case L'Ć': case L'Č': case L'Ç': out.push_back('C'); break;
            case L'ę': case L'é': case L'è': case L'ê': case L'ë': out.push_back('e'); break;
            case L'Ę': case L'É': case L'È': case L'Ê': case L'Ë': out.push_back('E'); break;
            case L'ł': out.push_back('l'); break;
            case L'Ł': out.push_back('L'); break;
            case L'ń': case L'ñ': out.push_back('n'); break;
            case L'Ń': case L'Ñ': out.push_back('N'); break;
            case L'ó': case L'ò': case L'ô': case L'ö': case L'õ': out.push_back('o'); break;
            case L'Ó': case L'Ò': case L'Ô': case L'Ö': case L'Õ': out.push_back('O'); break;
            case L'ś': case L'š': out.push_back('s'); break;
            case L'Ś': case L'Š': out.push_back('S'); break;
            case L'ź': case L'ż': case L'ž': out.push_back('z'); break;
            case L'Ź': case L'Ż': case L'Ž': out.push_back('Z'); break;
            default:
                if (wc >= 32 && wc <= 126) out.push_back((char)wc);
                else if (wc > 126) out.push_back('?');
                break;
        }
    }
    return out;
}

static void DrawDisplayObject(CRIggyVRBridge& bridge, Iggy* player, IggyDisplayObject* obj, float parentFlashX, float parentFlashY, float parentAlpha, float scaleX, float scaleY) {
    if (!obj || !obj->visible || obj->alpha <= 0.0f || parentAlpha <= 0.0f) return;

    // Scene filtering if ui_debug.txt specified a scene filter
    if (bridge.m_uiDebugEnabled && !bridge.m_uiDebugSceneFilter.empty() && player) {
        if (player->documentClass.find(bridge.m_uiDebugSceneFilter) == std::string::npos &&
            player->swfName.find(bridge.m_uiDebugSceneFilter) == std::string::npos) {
            return;
        }
    }

    // Flash stage coordinates (unscaled) — passed to children
    float flashX = parentFlashX + obj->x;
    float flashY = parentFlashY + obj->y;
    // FBO screen coordinates after scaling from SWF stage size to FBO resolution
    float globalX = flashX * scaleX;
    float globalY = flashY * scaleY;
    float w = obj->width * scaleX;
    float h = obj->height * scaleY;
    float globalAlpha = parentAlpha * obj->alpha;
    uint8_t a = (uint8_t)(globalAlpha * 255.0f);

    // Clip against FBO bounds
    if (globalX >= bridge.GetWidth() || globalY >= bridge.GetHeight() ||
        globalX + w <= 0 || globalY + h <= 0) {
        return;
    }

    // User request: remove Microsoft Store / Sklep tab completely
    if (!obj->label.empty()) {
        std::string labelStr = WStringToCleanAscii(obj->label);
        if (labelStr.find("Store") != std::string::npos || labelStr.find("Sklep") != std::string::npos) {
            obj->visible = false;
            obj->enabled = false;
            return;
        }
    }

    bool isListContainer = (obj->className.find("ButtonList") != std::string::npos ||
                            obj->className.find("listClasses") != std::string::npos ||
                            obj->name == "SavesList" || obj->name == "JoinList" ||
                            obj->name == "TexturePackSelector");

    bool isButton = !isListContainer &&
                    (obj->className.find("Button") != std::string::npos || 
                     obj->buttonId != -1 || 
                     obj->controlId != -1 ||
                     obj->name.find("Btn") != std::string::npos || 
                     obj->name.find("Button") != std::string::npos || 
                     obj->name == "Confirm" ||
                     obj->name == "NewWorld" ||
                     obj->name == "GameModeToggle" ||
                     obj->name == "MoreOptions" ||
                     obj->name == "Respawn" ||
                     obj->name == "ExitGame" ||
                     obj->name == "Difficulty");

    bool isTooltip = (obj->className.find("ToolTip") != std::string::npos ||
                      obj->name.find("Button_") == 0 || obj->name == "Button_Select");

    bool isHovered = false;
    if (isButton && bridge.m_lastCursorX >= (int)globalX && bridge.m_lastCursorX < (int)(globalX + w) &&
        bridge.m_lastCursorY >= (int)globalY && bridge.m_lastCursorY < (int)(globalY + h)) {
        isHovered = true;
    }

    bool isSelected = false;
    if (isButton && player) {
        if (obj->name.find("item_") == 0) {
            if (obj->isSelected || isHovered) isSelected = true;
        } else {
            if (obj->buttonId >= 0 && obj->buttonId == player->focusedButtonIndex) isSelected = true;
            if (obj->name == "Button1" && player->focusedButtonIndex == 0) isSelected = true;
            if (obj->isSelected || isHovered) isSelected = true;
        }
    }

    bool isPressed = isHovered && bridge.m_lastClicking;

    // Draw Button Box and Symbols
    if (w > 0 && h > 0) {
        if (obj->symbol && obj->symbol->textureId > 0) {
            uint32_t col = CRIggyVRBridge::MakeRGBA(255, 255, 255, a);
            IggyRenderGLES::Instance().DrawTexturedQuad(globalX, globalY, w, h, 0.0f, 0.0f, 1.0f, 1.0f, col, obj->symbol->textureId);
        }
        if (isButton) {
            IggyRenderGLES::Instance().DrawMinecraftButton(globalX, globalY, w, h, nullptr, isSelected, isPressed, obj->enabled, a);
        } else if (obj->name.find("Slot") != std::string::npos || obj->className.find("Slot") != std::string::npos || obj->name.find("slot_") == 0) {
            IggyRenderGLES::Instance().DrawMinecraftSlot(globalX, globalY, w > 0 ? w : 36.0f * scaleX, a);
        } else if (obj->name.find("Panel") != std::string::npos) {
            if (obj->name.find("Recess") != std::string::npos || obj->className.find("Recess") != std::string::npos) {
                uint32_t recessFill = CRIggyVRBridge::MakeRGBA(20, 20, 20, (uint8_t)(a * 0.55f));
                uint32_t recessDark = CRIggyVRBridge::MakeRGBA(10, 10, 10, (uint8_t)(a * 0.80f));
                uint32_t recessLight = CRIggyVRBridge::MakeRGBA(60, 60, 60, (uint8_t)(a * 0.80f));
                IggyRenderGLES::Instance().DrawBevelBox(globalX, globalY, w, h,
                                    recessFill, recessDark, recessLight, 2.0f);
            } else {
                IggyRenderGLES::Instance().DrawMinecraftPanel(globalX, globalY, w, h, a);
            }
        }

        // Custom draw hook for 3D items, blocks, player models, and slot controls
        if (g_customDrawCallback && player && (obj->name.find("slot_") == 0 || obj->name == "pointerIcon" || obj->name == "player" || obj->name.find("Slot") != std::string::npos)) {
            IggyRenderGLES::Instance().Flush();
            IggyCustomDrawCallbackRegion region;
            memset(&region, 0, sizeof(region));
            std::wstring wname(obj->name.begin(), obj->name.end());
            region.name = (IggyUTF16*)wname.c_str();
            region.x0 = globalX;
            region.y0 = globalY;
            region.x1 = globalX + (w > 0.0f ? w : 48.0f * scaleX);
            region.y1 = globalY + (h > 0.0f ? h : 48.0f * scaleY);
            region.rgba_mul[0] = 1.0f;
            region.rgba_mul[1] = 1.0f;
            region.rgba_mul[2] = 1.0f;
            region.rgba_mul[3] = globalAlpha;
            g_customDrawCallback(g_customDrawUserData, player, &region);
        }
    }

    // Label / Text rendering with authentic Minecraft font
    if (!obj->label.empty()) {
        std::string text = WStringToCleanAscii(obj->label);
        if (isButton) {
            float scale = (h >= 50.0f) ? 2.5f : 2.0f;
            float textW = IggyRenderGLES::Instance().GetMinecraftStringWidth(text.c_str(), scale);
            if (textW > w - 24.0f) {
                scale = (h >= 50.0f) ? 2.0f : 1.5f;
                textW = IggyRenderGLES::Instance().GetMinecraftStringWidth(text.c_str(), scale);
            }
            float textX = globalX + (w - textW) * 0.5f;
            float textY = globalY + (h - 8.0f * scale) * 0.5f;
            uint32_t textColor = isSelected ? 0xFF55FFFF : (obj->enabled ? 0xFFE0E0E0 : 0xFFA0A0A0);
            IggyRenderGLES::Instance().DrawMinecraftFont(textX, textY, text.c_str(), textColor, scale, true);
        } else if (isTooltip) {
            const char* badgeText = "A";
            uint32_t badgeColor = 0xFF32B432;
            if (obj->name == "Button_B") { badgeText = "B"; badgeColor = 0xFFDC3232; }
            else if (obj->name == "Button_X") { badgeText = "X"; badgeColor = 0xFF3264DC; }
            else if (obj->name == "Button_Y") { badgeText = "Y"; badgeColor = 0xFFDCC828; }
            else if (obj->name == "Button_Select" || obj->name == "Button_A") { badgeText = "A"; badgeColor = 0xFF32B432; }
            else if (obj->name.find("Trigger") != std::string::npos) { badgeText = "RT"; badgeColor = 0xFF646464; }
            else if (obj->name.find("Bumper") != std::string::npos) { badgeText = "RB"; badgeColor = 0xFF646464; }

            float badgeW = 28.0f * scaleX, badgeH = 28.0f * scaleY;
            IggyRenderGLES::Instance().DrawBevelBox(globalX, globalY, badgeW, badgeH, badgeColor, 0xFFFFFFFF, 0xFF141414, 2.0f);
            IggyRenderGLES::Instance().DrawMinecraftFont(globalX + 9.0f * scaleX, globalY + 6.0f * scaleY, badgeText, 0xFFFFFFFF, 2.0f, false);
            IggyRenderGLES::Instance().DrawMinecraftFont(globalX + badgeW + 8.0f * scaleX, globalY + 6.0f * scaleY, text.c_str(), 0xFFF0F0F0, 2.0f, true);
        } else if (obj->name.find("Title") != std::string::npos || obj->className.find("Label_Black") != std::string::npos) {
            float scale = 2.0f;
            float textX = globalX + 8.0f;
            float textY = globalY + 4.0f;
            IggyRenderGLES::Instance().DrawMinecraftFont(textX, textY, text.c_str(), 0xFFFFFFFF, scale, true);
        } else if (obj->name == "NoGames") {
            float scale = 2.0f;
            float textW = IggyRenderGLES::Instance().GetMinecraftStringWidth(text.c_str(), scale);
            float textX = globalX + (w - textW) * 0.5f;
            float textY = globalY + (h - 8.0f * scale) * 0.5f;
            IggyRenderGLES::Instance().DrawMinecraftFont(textX, textY, text.c_str(), 0xFFB4B4B4, scale, true);
        } else {
            float scale = 2.0f;
            uint32_t textColor = 0xFFF0F0F0;
            IggyRenderGLES::Instance().DrawMinecraftFont(globalX, globalY, text.c_str(), textColor, scale, true);
        }
    } else if (obj->name == "iggy_Splash" && obj->visible) {
        IggyRenderGLES::Instance().DrawMinecraftFont(globalX, globalY, "Flaxkikare!", 0xFF00FFFF, 3.0f, true);
    }

    // Debug bounds overlay (GPU-rendered)
    if (bridge.m_uiDebugEnabled) {
        IggyRenderGLES::Instance().DrawBevelBox(globalX, globalY, w, h,
            0x4000FF00, 0xFF00FF00, 0xFF007700, 1.0f);
        IggyRenderGLES::Instance().DrawMinecraftFont(globalX + 2.0f, globalY + 2.0f,
            obj->name.c_str(), 0xFF00FF00, 1.0f, false);
    }

    // Handle button click via VR pointer
    if (isButton && isHovered && bridge.m_justClicked && (obj->buttonId >= 0 || obj->controlId >= 0) && g_as3ExternalCallback && player) {
        uint8_t callBuf[sizeof(IggyExternalFunctionCallUTF16) + sizeof(IggyDataValue) * 2];
        memset(callBuf, 0, sizeof(callBuf));
        IggyExternalFunctionCallUTF16* call = (IggyExternalFunctionCallUTF16*)callBuf;
        const wchar_t fnName[] = L"handlePress";
        call->function_name.string = (IggyUTF16*)fnName;
        call->function_name.length = (S32)wcslen(fnName);
        call->num_arguments = 2;
        call->arguments[0].type = IGGY_DATATYPE_number;
        call->arguments[0].number = (double)(obj->controlId >= 0 ? obj->controlId : obj->buttonId);
        call->arguments[1].type = IGGY_DATATYPE_number;
        call->arguments[1].number = (double)obj->childId;
        __android_log_print(ANDROID_LOG_INFO, LOG_TAG, "[IGGY CLICK] Triggered %s (controlId=%.0f, childId=%.0f, player=%p, userdata=%p)",
                            obj->name.c_str(), call->arguments[0].number, call->arguments[1].number, player, player ? player->userdata : nullptr);
        g_as3ExternalCallback(g_as3UserData, player, call);
    }

    // Render children sorted by depth — pass flash-space coords to children
    std::vector<IggyDisplayObject*> sortedChildren;
    sortedChildren.reserve(obj->children.size());
    for (auto& pair : obj->children) {
        if (pair.second) sortedChildren.push_back(pair.second.get());
    }
    std::stable_sort(sortedChildren.begin(), sortedChildren.end(), [](IggyDisplayObject* a, IggyDisplayObject* b) {
        return a->depth < b->depth;
    });
    for (auto* child : sortedChildren) {
        DrawDisplayObject(bridge, player, child, flashX, flashY, globalAlpha, scaleX, scaleY);
    }
}

RADEXPFUNC void RADEXPLINK IggyPlayerDraw(Iggy *f) {
    if (!f) return;
    auto& bridge = CRIggyVRBridge::Instance();

    // gdraw_GL_SetTileOrigin (called just before renderScenes) may set the GL viewport to a
    // sub-region of the FBO (e.g. right half, for split-screen compatibility).  Reset it here
    // so all our draws cover the full 1920×1080 FBO — fixes the "left half transparent" bug.
    glViewport(0, 0, (int)bridge.GetWidth(), (int)bridge.GetHeight());

    // FBO lifecycle is managed by ConsoleUIController::render() (outer BeginUIRender/EndUIRender).
    // We only draw into the already-bound FBO here; no clearing or binding from this function.

    // Debug filter check: if filtering to single scene, only draw that scene
    if (bridge.m_uiDebugEnabled && !bridge.m_uiDebugSceneFilter.empty()) {
        if (f->documentClass.find(bridge.m_uiDebugSceneFilter) == std::string::npos &&
            f->swfName.find(bridge.m_uiDebugSceneFilter) == std::string::npos) {
            return;
        }
    }

    // Panorama SWF — rendered as VR 3D skybox, skip UI quad
    if (f->documentClass.find("Panorama") != std::string::npos || f->swfName.find("Panorama") != std::string::npos) {
        return;
    }
    // Overlay SWFs (HUD, ToolTips, Tutorial, skins) need ActionScript for positioning — skip
    if (f->documentClass.find("Hud") != std::string::npos ||
        f->documentClass.find("ToolTip") != std::string::npos ||
        f->swfName.find("ToolTip") != std::string::npos ||
        f->documentClass.find("Tutorial") != std::string::npos ||
        f->documentClass.find("skin") != std::string::npos) {
        return;
    }

    // One-time startup log per SWF name for diagnostics
    {
        static std::unordered_set<std::string> s_loggedOnce;
        if (s_loggedOnce.find(f->swfName) == s_loggedOnce.end()) {
            s_loggedOnce.insert(f->swfName);
            __android_log_print(ANDROID_LOG_INFO, LOG_TAG, "[IGGY FIRST DRAW] swf=%s doc=%s %dx%d",
                f->swfName.c_str(), f->documentClass.c_str(),
                f->properties.movie_width_in_pixels, f->properties.movie_height_in_pixels);
        }
    }

    int cx = bridge.m_lastCursorX, cy = bridge.m_lastCursorY;

    // ---- ComponentLogo — just the logo banner, no background ----
    if (f->documentClass.find("Logo") != std::string::npos && f->documentClass.find("MainMenu") == std::string::npos) {
        IggyRenderGLES::Instance().DrawMinecraftLogo((1920.0f - 822.0f) * 0.5f, 55.0f);
        IggyRenderGLES::Instance().Flush();
        return;
    }

    // ---- Main Menu — full screen with real textures from res/gui/gui.png ----
    if (f->documentClass.find("MainMenu") != std::string::npos) {
        IggyRenderGLES::Instance().DrawMainMenuScreen(cx, cy);
        // Build marker — bottom strip, lets us verify which APK is actually on the headset
        IggyRenderGLES::Instance().DrawCenteredMinecraftFont(1030.0f, "VR BUILD 09.10 #5", 0xFF777777, 2.0f, false);

        if (bridge.m_justClicked && cx >= 0 && cy >= 0) {
            // MUST match btnStartY/btnStep/btnW/btnH in IggyRenderGLES::DrawMainMenuScreen
            const float btnW = 760.0f, btnH = 100.0f;
            const float btnX = (1920.0f - btnW) * 0.5f;
            const float btnStartY = 200.0f, btnStep = 118.0f;
            auto inBtn = [&](float by) { return cx>=(int)btnX&&cx<=(int)(btnX+btnW)&&cy>=(int)by&&cy<=(int)(by+btnH); };
            if      (inBtn(btnStartY + 0*btnStep)) { g_pendingUIScene = (int)eUIScene_LoadCreateJoinMenu; g_pendingUISceneSet = true; }
            else if (inBtn(btnStartY + 1*btnStep)) { g_pendingUIScene = (int)eUIScene_CreateWorldMenu;    g_pendingUISceneSet = true; }
            else if (inBtn(btnStartY + 2*btnStep)) { g_pendingUIScene = (int)eUIScene_LoadOrJoinMenu;     g_pendingUISceneSet = true; }
            else if (inBtn(btnStartY + 4*btnStep)) { g_pendingUIScene = (int)eUIScene_HelpAndOptionsMenu; g_pendingUISceneSet = true; }
            else if (inBtn(btnStartY + 5*btnStep)) { g_pendingUIScene = (int)eUIScene_COUNT;              g_pendingUISceneSet = true; }
        }
        IggyRenderGLES::Instance().Flush();
        return;
    }

    // ---- Pause Menu ----
    if (f->documentClass.find("Pause") != std::string::npos || f->swfName.find("Pause") != std::string::npos) {
        IggyRenderGLES::Instance().DrawRect(0.0f, 0.0f, 1920.0f, 1080.0f, 0xCC000000);
        IggyRenderGLES::Instance().DrawCenteredMinecraftFont(120.0f, "Game Menu", 0xFFFFFFFF, 6.0f, true);
        const float bW = 760.0f, bH = 100.0f, bX = (1920.0f-bW)*0.5f, bY0 = 260.0f, bStep = 118.0f;
        auto hovP = [&](float by){ return cx>=(int)bX&&cx<=(int)(bX+bW)&&cy>=(int)by&&cy<=(int)(by+bH); };
        IggyRenderGLES::Instance().DrawMinecraftButton(bX, bY0+0*bStep, bW, bH, "Back to Game",  hovP(bY0+0*bStep), false, true);
        IggyRenderGLES::Instance().DrawMinecraftButton(bX, bY0+1*bStep, bW, bH, "Save & Quit",   hovP(bY0+1*bStep), false, true);
        IggyRenderGLES::Instance().DrawMinecraftButton(bX, bY0+2*bStep, bW, bH, "Options",       hovP(bY0+2*bStep), false, true);
        // Toggle game mode (Survival ↔ Creative) — useful for testing mechanics
        int gm = IggyRenderGLES::VRGetViewDistance(); // reuse VR helper just to test; game mode from options
        const char* gmToggleLabel = "Switch to Creative Mode";
        IggyRenderGLES::Instance().DrawMinecraftButton(bX, bY0+3*bStep, bW, bH, gmToggleLabel, hovP(bY0+3*bStep), false, true);
        if (bridge.m_justClicked) {
            if (hovP(bY0+0*bStep)) { g_pendingUIScene=-3; g_pendingUISceneSet=true; }
            if (hovP(bY0+1*bStep)) { g_pendingUIScene=(int)eUIScene_MainMenu; g_pendingUISceneSet=true; }
            if (hovP(bY0+2*bStep)) { g_pendingUIScene=(int)eUIScene_HelpAndOptionsMenu; g_pendingUISceneSet=true; }
            if (hovP(bY0+3*bStep)) { g_pendingUIScene=-5; g_pendingUISceneSet=true; } // Toggle Creative/Survival
        }
        IggyRenderGLES::Instance().Flush();
        return;
    }

    // ---- Death Menu ----
    if (f->documentClass.find("DeathMenu") != std::string::npos || f->swfName.find("DeathMenu") != std::string::npos) {
        IggyRenderGLES::Instance().DrawRect(0.0f, 0.0f, 1920.0f, 1080.0f, 0xCC000050);
        IggyRenderGLES::Instance().DrawCenteredMinecraftFont(300.0f, "You died!", 0xFF5555FF, 4.0f, true);
        const float bW=400.0f,bH=44.0f,bX=(1920.0f-bW)*0.5f;
        IggyRenderGLES::Instance().DrawMinecraftButton(bX, 440.0f, bW, bH, "Respawn",    false, false, true);
        IggyRenderGLES::Instance().DrawMinecraftButton(bX, 498.0f, bW, bH, "Main Menu",  false, false, true);
        if (bridge.m_justClicked) {
            if (cy>=440&&cy<=484&&cx>=(int)bX&&cx<=(int)(bX+bW)) { g_pendingUIScene=-2; g_pendingUISceneSet=true; } // respawn
            if (cy>=498&&cy<=542&&cx>=(int)bX&&cx<=(int)(bX+bW)) { g_pendingUIScene=(int)eUIScene_MainMenu; g_pendingUISceneSet=true; }
        }
        IggyRenderGLES::Instance().Flush();
        return;
    }

    // ---- Progress / Loading ----
    if (f->documentClass.find("Progress") != std::string::npos || f->swfName.find("Progress") != std::string::npos) {
        IggyRenderGLES::Instance().DrawPanoramaBackground();
        IggyRenderGLES::Instance().DrawMinecraftLogo((1920.0f-548.0f)*0.5f, 120.0f);
        IggyRenderGLES::Instance().DrawCenteredMinecraftFont(360.0f, "Loading world...", 0xFFFFFFFF, 3.0f, true);
        float bW=750.0f,bH=32.0f,bX=(1920.0f-bW)*0.5f,bY=460.0f;
        IggyRenderGLES::Instance().DrawMinecraftSlot(bX, bY, bW, 200);
        // Animated progress bar — oscillates 20-80% so the player can tell loading is happening.
        float t = (float)(0.5 + 0.3 * sin(GetCurrentTimeSeconds() * 1.8));
        IggyRenderGLES::Instance().DrawRect(bX+2.0f, bY+2.0f, (bW-4.0f)*t, bH-4.0f, 0xFF3CD23C);
        IggyRenderGLES::Instance().Flush();
        return;
    }

    // ---- Save Message ----
    if (f->documentClass.find("SaveMessage") != std::string::npos || f->swfName.find("SaveMessage") != std::string::npos) {
        float bW=500.0f,bH=200.0f,bX=(1920.0f-bW)*0.5f,bY=(1080.0f-bH)*0.5f;
        IggyRenderGLES::Instance().DrawMinecraftPanel(bX, bY, bW, bH, 230);
        IggyRenderGLES::Instance().DrawCenteredMinecraftFont(bY+60.0f, "Saving...", 0xFF404040, 3.0f, true);
        IggyRenderGLES::Instance().Flush();
        return;
    }

    // Cursor lambda — shared by all interactive scene handlers below
    auto drawCursor = [&]() {
        if (bridge.m_lastCursorX >= 0 && bridge.m_lastCursorY >= 0) {
            uint32_t col = bridge.m_lastClicking ? 0xFF3232FF : 0xFFFFFFFF;
            IggyRenderGLES::Instance().DrawRect((float)cx - 3.0f, (float)cy - 3.0f, 6.0f, 6.0f, col);
            IggyRenderGLES::Instance().DrawRect((float)cx - 7.0f, (float)cy - 1.0f, 14.0f, 2.0f, col);
            IggyRenderGLES::Instance().DrawRect((float)cx - 1.0f, (float)cy - 7.0f, 2.0f, 14.0f, col);
        }
    };

    // Helper: apply SWF-space scaling and render display objects into 1920x1080 FBO
    auto drawScaledObjects = [&]() {
        float swfW = (float)f->properties.movie_width_in_pixels;
        float swfH = (float)f->properties.movie_height_in_pixels;
        float scaleX = (swfW > 0.0f) ? (float)bridge.GetWidth() / swfW : 1.0f;
        float scaleY = (swfH > 0.0f) ? (float)bridge.GetHeight() / swfH : 1.0f;
        if (f->rootObject) DrawDisplayObject(bridge, f, f->rootObject.get(), 0.0f, 0.0f, 1.0f, scaleX, scaleY);
    };

    // ---- Container menus (Inventory 2x2, Crafting Table 3x3, Chest, Furnace, ...) ----
    // Data-driven from the engine's AbstractContainerMenu: crafting grids, result slot,
    // armor and contents come straight from player->containerMenu, and VR cursor clicks
    // are routed into AbstractContainerMenu::clicked (real pickup/place/craft).
    auto handleContainerMenu = [&](const char* title) {
        IggyRenderGLES::Instance().DrawContainerMenuGUI(960.0f, 540.0f, 3.5f, title, cx, cy,
            bridge.m_justClicked, bridge.m_justAltClicked, bridge.m_justQuickMoved);
        drawCursor();
        IggyRenderGLES::Instance().Flush();
    };

    // ---- Crafting Table ----
    if (f->documentClass.find("Crafting") != std::string::npos || f->swfName == "CraftingMenu") {
        handleContainerMenu("Crafting");
        return;
    }

    // ---- Player Inventory (2x2 crafting) ----
    if (f->documentClass.find("Inventory") != std::string::npos || f->swfName == "InventoryMenu") {
        handleContainerMenu("Inventory");
        return;
    }

    // ---- Container / Chest / Dispenser ----
    if (f->documentClass.find("Container") != std::string::npos ||
        f->documentClass.find("Chest") != std::string::npos || f->swfName == "ContainerMenu" ||
        f->documentClass.find("Trap") != std::string::npos || f->swfName.find("Trap") != std::string::npos) {
        handleContainerMenu("Container");
        return;
    }

    // ---- Furnace ----
    if (f->documentClass.find("Furnace") != std::string::npos || f->swfName.find("Furnace") != std::string::npos) {
        handleContainerMenu("Furnace");
        return;
    }

    // ---- Brewing Stand ----
    if (f->documentClass.find("Brewing") != std::string::npos || f->swfName.find("Brewing") != std::string::npos) {
        handleContainerMenu("Brewing Stand");
        return;
    }

    // ---- Enchanting Table ----
    if (f->documentClass.find("Enchant") != std::string::npos || f->swfName.find("Enchant") != std::string::npos) {
        handleContainerMenu("Enchanting Table");
        return;
    }

    // ---- Anvil ----
    if (f->documentClass.find("Anvil") != std::string::npos || f->swfName.find("Anvil") != std::string::npos) {
        handleContainerMenu("Anvil");
        return;
    }

    // ---- Hopper ----
    if (f->documentClass.find("Hopper") != std::string::npos || f->swfName.find("Hopper") != std::string::npos) {
        handleContainerMenu("Hopper");
        return;
    }

    // ---- Beacon ----
    if (f->documentClass.find("Beacon") != std::string::npos || f->swfName.find("Beacon") != std::string::npos) {
        handleContainerMenu("Beacon");
        return;
    }

    // ---- Load / Create / Join World List ----
    if (f->documentClass.find("LoadCreate") != std::string::npos || f->swfName.find("LoadCreate") != std::string::npos ||
        f->documentClass.find("LoadOrJoin")  != std::string::npos || f->swfName.find("LoadOrJoin")  != std::string::npos ||
        f->documentClass.find("LoadAndCreate") != std::string::npos ||
        f->documentClass.find("SavesList")   != std::string::npos) {

        // ---- Original LCE-style tabbed Load/Create/Join window ----
        // Layout matches the original Console Edition screenshots:
        // [  Load  ] [ Create  ] [ Multiplayer ]   ← tab bar
        // ┌──────────────────────────────────────┐
        // │  World entry 1                       │
        // │  World entry 2  ...                  │
        // └──────────────────────────────────────┘
        static int s_activeTab = 0;  // 0=Load  1=Create  2=Multiplayer

        IggyRenderGLES::Instance().DrawPanoramaBackground();

        // Central window — mirrors the proportions from original LCE screenshots
        const float winW = 1280.0f, winX = (1920.0f - winW) * 0.5f;
        const float tabH = 90.0f,  tabY = 130.0f;
        const float listY = tabY + tabH, listH = 780.0f;

        // Three tabs (Load / Create / Multiplayer) — same style as original
        const float tabW = winW / 3.0f;
        static const char* s_tabNames[] = { "Load", "Create", "Multiplayer" };
        for (int t = 0; t < 3; ++t) {
            float tx = winX + t * tabW;
            bool sel = (s_activeTab == t);
            bool hovT = cx>=(int)tx&&cx<=(int)(tx+tabW)&&cy>=(int)tabY&&cy<=(int)(tabY+tabH);
            // Selected tab is lighter (active), others darker
            uint32_t tabColor = sel ? 0xFFD8D8D8 : 0xFF8A8A8A;
            uint32_t borderColor = sel ? 0xFF606060 : 0xFF404040;
            IggyRenderGLES::Instance().DrawRect(tx, tabY, tabW, tabH, tabColor);
            IggyRenderGLES::Instance().DrawRect(tx, tabY, tabW, 3.0f, borderColor);
            IggyRenderGLES::Instance().DrawRect(tx, tabY, 3.0f, tabH, borderColor);
            IggyRenderGLES::Instance().DrawRect(tx+tabW-3.0f, tabY, 3.0f, tabH, borderColor);
            if (!sel) IggyRenderGLES::Instance().DrawRect(tx, tabY+tabH-3.0f, tabW, 3.0f, 0xFF404040);
            uint32_t txtColor = sel ? 0xFF202020 : 0xFFE8E8E8;
            float tw = IggyRenderGLES::Instance().GetMinecraftStringWidth(s_tabNames[t], 4.0f);
            IggyRenderGLES::Instance().DrawMinecraftFont(tx+(tabW-tw)*0.5f, tabY+(tabH-32.0f)*0.5f, s_tabNames[t], txtColor, 4.0f, false);
            if (hovT && bridge.m_justClicked) s_activeTab = t;
        }

        // Main content panel
        IggyRenderGLES::Instance().DrawMinecraftPanel(winX, listY, winW, listH, 230);

        // Content depending on active tab
        const float itemX = winX + 14.0f, itemW = winW - 28.0f;
        const float itemH = 96.0f, itemStep = 110.0f;
        float itemY = listY + 14.0f;

        if (s_activeTab == 0) {
            // ---- Load tab: saved worlds list ----
            std::vector<IggyDisplayObject*> worldEntries;
            {
                auto slIt = f->displayObjects.find("SavesList");
                if (slIt != f->displayObjects.end() && slIt->second) {
                    for (auto& ch : slIt->second->children)
                        if (ch.second && ch.second->visible) worldEntries.push_back(ch.second.get());
                }
            }
            std::sort(worldEntries.begin(), worldEntries.end(),
                      [](IggyDisplayObject* a, IggyDisplayObject* b){ return a->depth < b->depth; });

            if (worldEntries.empty()) {
                float hw = IggyRenderGLES::Instance().GetMinecraftStringWidth("Loading worlds...", 3.5f);
                IggyRenderGLES::Instance().DrawMinecraftFont(winX+(winW-hw)*0.5f, listY+listH*0.5f-20.0f, "Loading worlds...", 0xFF888888, 3.5f, false);
            } else {
                for (IggyDisplayObject* item : worldEntries) {
                    if (itemY + itemH > listY + listH - 8.0f) break;
                    bool hov = cx>=(int)itemX&&cx<=(int)(itemX+itemW)&&cy>=(int)itemY&&cy<=(int)(itemY+itemH);
                    std::string lbl = WStringToCleanAscii(item->label);
                    if (lbl.empty()) lbl = "Unnamed World";
                    IggyRenderGLES::Instance().DrawMinecraftButton(itemX, itemY, itemW, itemH, lbl.c_str(), hov, hov&&bridge.m_lastClicking, item->enabled);
                    if (hov && bridge.m_justClicked && g_as3ExternalCallback) {
                        uint8_t buf[sizeof(IggyExternalFunctionCallUTF16)+sizeof(IggyDataValue)*2];
                        memset(buf,0,sizeof(buf));
                        auto* call=(IggyExternalFunctionCallUTF16*)buf;
                        const wchar_t fn[]=L"handlePress";
                        call->function_name.string=(IggyUTF16*)fn; call->function_name.length=(S32)wcslen(fn);
                        call->num_arguments=2;
                        call->arguments[0].type=IGGY_DATATYPE_number; call->arguments[0].number=(double)(item->controlId>=0?item->controlId:item->buttonId);
                        call->arguments[1].type=IGGY_DATATYPE_number; call->arguments[1].number=(double)item->childId;
                        g_as3ExternalCallback(g_as3UserData,f,call);
                    }
                    itemY += itemStep;
                }
            }

        } else if (s_activeTab == 1) {
            // ---- Create tab ----
            extern int g_pendingCreateSeed;
            extern int g_pendingCreateGameMode;
            extern unsigned int g_pendingCreateWorldXZ;
            static int s_gmMode = 0, s_wsSize = 0;

            static const char* s_gm[] = {"Game Mode: Survival","Game Mode: Creative","Game Mode: Adventure"};
            static const char* s_ws[] = {"World Size: Classic","World Size: Large"};
            bool h0=cx>=(int)itemX&&cx<=(int)(itemX+itemW)&&cy>=(int)itemY&&cy<=(int)(itemY+itemH);
            IggyRenderGLES::Instance().DrawMinecraftButton(itemX,itemY,itemW,itemH,s_gm[s_gmMode],h0,h0&&bridge.m_lastClicking,true); itemY+=itemStep;
            bool h1=cx>=(int)itemX&&cx<=(int)(itemX+itemW)&&cy>=(int)itemY&&cy<=(int)(itemY+itemH);
            IggyRenderGLES::Instance().DrawMinecraftButton(itemX,itemY,itemW,itemH,s_ws[s_wsSize],h1,h1&&bridge.m_lastClicking,true); itemY+=itemStep+20.0f;
            bool hcr=cx>=(int)itemX&&cx<=(int)(itemX+itemW)&&cy>=(int)itemY&&cy<=(int)(itemY+itemH);
            IggyRenderGLES::Instance().DrawMinecraftButton(itemX,itemY,itemW,itemH,"Create New World",hcr,hcr&&bridge.m_lastClicking,true); itemY+=itemStep;
            bool htut=cx>=(int)itemX&&cx<=(int)(itemX+itemW)&&cy>=(int)itemY&&cy<=(int)(itemY+itemH);
            IggyRenderGLES::Instance().DrawMinecraftButton(itemX,itemY,itemW,itemH,"Play Tutorial",htut,htut&&bridge.m_lastClicking,true);
            if (bridge.m_justClicked) {
                float fY = listY + 14.0f;
                if (cx>=(int)itemX&&cx<=(int)(itemX+itemW)&&cy>=(int)fY&&cy<=(int)(fY+itemH)) { s_gmMode=(s_gmMode+1)%3; }
                fY+=itemStep;
                if (cx>=(int)itemX&&cx<=(int)(itemX+itemW)&&cy>=(int)fY&&cy<=(int)(fY+itemH)) { s_wsSize=(s_wsSize+1)%2; }
                fY+=itemStep+20.0f;
                if (cx>=(int)itemX&&cx<=(int)(itemX+itemW)&&cy>=(int)fY&&cy<=(int)(fY+itemH)) {
                    g_pendingCreateSeed=0; g_pendingCreateGameMode=s_gmMode;
                    g_pendingCreateWorldXZ=(s_wsSize==0)?862u:3072u;
                    g_pendingUIScene=-4; g_pendingUISceneSet=true;
                }
                fY+=itemStep;
                if (cx>=(int)itemX&&cx<=(int)(itemX+itemW)&&cy>=(int)fY&&cy<=(int)(fY+itemH)) {
                    g_pendingUIScene=-6; g_pendingUISceneSet=true; // Play Tutorial
                }
            }

        } else {
            // ---- Multiplayer tab: live LAN session list (fed by main.cpp discovery pump) ----
            if (g_lanJoinState == 1) {
                float hw = IggyRenderGLES::Instance().GetMinecraftStringWidth("Connecting...", 3.5f);
                IggyRenderGLES::Instance().DrawMinecraftFont(winX+(winW-hw)*0.5f, listY+40.0f, "Connecting...", 0xFFFFFFFF, 3.5f, false);
            } else if (g_lanJoinState == 2) {
                float hw = IggyRenderGLES::Instance().GetMinecraftStringWidth("Connection failed", 3.5f);
                IggyRenderGLES::Instance().DrawMinecraftFont(winX+(winW-hw)*0.5f, listY+40.0f, "Connection failed", 0xFFFF5555, 3.5f, false);
            }
            if (g_lanSessions.empty()) {
                if (g_lanJoinState == 0) {
                    float hw = IggyRenderGLES::Instance().GetMinecraftStringWidth("Searching for LAN games...", 3.5f);
                    IggyRenderGLES::Instance().DrawMinecraftFont(winX+(winW-hw)*0.5f, listY+listH*0.5f-20.0f, "Searching for LAN games...", 0xFF888888, 3.5f, false);
                }
            } else {
                for (size_t si = 0; si < g_lanSessions.size(); ++si) {
                    if (itemY + itemH > listY + listH - 8.0f) break;
                    VRLanSessionInfo& ls = g_lanSessions[si];
                    char lbl[128];
                    snprintf(lbl, sizeof(lbl), "%s  [%d/%d]  %s", ls.name, ls.players, ls.maxPlayers, ls.ip);
                    bool hovS = cx>=(int)itemX&&cx<=(int)(itemX+itemW)&&cy>=(int)itemY&&cy<=(int)(itemY+itemH);
                    IggyRenderGLES::Instance().DrawMinecraftButton(itemX, itemY, itemW, itemH, lbl, hovS, hovS&&bridge.m_lastClicking, ls.joinable);
                    if (hovS && bridge.m_justClicked && ls.joinable) {
                        strncpy(g_pendingLanJoinIP, ls.ip, sizeof(g_pendingLanJoinIP)-1);
                        g_pendingLanJoinIP[sizeof(g_pendingLanJoinIP)-1] = 0;
                        g_pendingLanJoinPort = ls.port;
                        g_pendingLanJoin = true;
                    }
                    itemY += itemStep;
                }
            }
        }

        drawCursor();
        IggyRenderGLES::Instance().Flush();
        return;
    }

    // ---- Create World ----
    if (f->documentClass.find("CreateWorld") != std::string::npos || f->swfName == "CreateWorldMenu") {
        // Options persist across redraws
        static int s_gameMode  = 0;   // 0=Survival  1=Creative  2=Adventure
        static int s_worldSize = 0;   // 0=Classic(862) 1=Large(3072)

        extern int g_pendingCreateSeed;
        extern int g_pendingCreateGameMode;
        extern unsigned int g_pendingCreateWorldXZ;

        IggyRenderGLES::Instance().DrawPanoramaBackground();
        IggyRenderGLES::Instance().DrawMinecraftLogo((1920.0f - 822.0f) * 0.5f, 30.0f);
        IggyRenderGLES::Instance().DrawCenteredMinecraftFont(140.0f, "Create New World", 0xFFFFFFFF, 5.0f, true);

        const float pX = (1920.0f - 900.0f) * 0.5f, pY = 220.0f, pW = 900.0f, pH = 740.0f;
        IggyRenderGLES::Instance().DrawMinecraftPanel(pX, pY, pW, pH, 215);

        const float bX = pX + 20.0f, bW = pW - 40.0f, bH = 100.0f, bStep = 118.0f;
        float bY = pY + 28.0f;
        auto hovC = [&](float by){ return cx>=(int)bX&&cx<=(int)(bX+bW)&&cy>=(int)by&&cy<=(int)(by+bH); };

        // Game Mode selector
        static const char* s_gmLabels[] = {"Game Mode: Survival","Game Mode: Creative","Game Mode: Adventure"};
        IggyRenderGLES::Instance().DrawMinecraftButton(bX, bY, bW, bH, s_gmLabels[s_gameMode], hovC(bY), hovC(bY)&&bridge.m_lastClicking, true);
        bY += bStep;

        // World Size selector
        static const char* s_wsLabels[] = {"World Size: Classic (862)", "World Size: Large (3072)"};
        IggyRenderGLES::Instance().DrawMinecraftButton(bX, bY, bW, bH, s_wsLabels[s_worldSize], hovC(bY), hovC(bY)&&bridge.m_lastClicking, true);
        bY += bStep;

        // Separator line
        IggyRenderGLES::Instance().DrawRect(bX, bY, bW, 2.0f, 0xFF555555);
        bY += 14.0f;

        // Create World button (green-ish - use hover to show selection)
        bool hovCreate = hovC(bY);
        IggyRenderGLES::Instance().DrawMinecraftButton(bX, bY, bW, bH, ">>> Create World <<<", hovCreate, hovCreate&&bridge.m_lastClicking, true);
        bY += bStep;

        // Back button
        IggyRenderGLES::Instance().DrawMinecraftButton(bX, bY, bW, bH, "Back", hovC(bY), hovC(bY)&&bridge.m_lastClicking, true);

        if (bridge.m_justClicked) {
            float fBY = pY + 28.0f;
            if (hovC(fBY)) { s_gameMode = (s_gameMode + 1) % 3; }          // cycle game mode
            fBY += bStep;
            if (hovC(fBY)) { s_worldSize = (s_worldSize + 1) % 2; }        // toggle world size
            fBY += bStep + 14.0f;
            if (hovC(fBY)) {                                                  // Create World
                g_pendingCreateSeed = 0; // random
                g_pendingCreateGameMode = s_gameMode;
                g_pendingCreateWorldXZ  = (s_worldSize == 0) ? 862u : 3072u;
                g_pendingUIScene = -4;
                g_pendingUISceneSet = true;
            }
            fBY += bStep;
            if (hovC(fBY)) { g_pendingUIScene = (int)eUIScene_MainMenu; g_pendingUISceneSet = true; } // Back
        }
        drawCursor();
        IggyRenderGLES::Instance().Flush();
        return;
    }

    // ---- Help & Options / Settings ----
    if (f->documentClass.find("Options") != std::string::npos || f->swfName.find("Options") != std::string::npos ||
        f->documentClass.find("Settings") != std::string::npos || f->swfName.find("Settings") != std::string::npos ||
        f->documentClass.find("HelpAndOptions") != std::string::npos) {
        // Use VRGetXxx/VRSetXxx helpers — Minecraft.h cannot be included in IggyShim.cpp
        // directly (requires game-engine prerequisites unavailable in this translation unit).
        IggyRenderGLES::Instance().DrawRect(0.0f, 0.0f, 1920.0f, 1080.0f, 0xCC000000);

        // Sub-views: 0=main 1=Video Settings 2=Music & Sounds 3=Controls
        static int s_optView = 0;

        const float colW = 700.0f, colH = 100.0f, colStep = 118.0f;
        const float lX = (1920.0f * 0.5f) - colW - 15.0f;
        const float rX = (1920.0f * 0.5f) + 15.0f;
        const float bY0 = 180.0f;

        auto hovL = [&](float by) { return cx>=(int)lX&&cx<=(int)(lX+colW)&&cy>=(int)by&&cy<=(int)(by+colH); };
        auto hovR = [&](float by) { return cx>=(int)rX&&cx<=(int)(rX+colW)&&cy>=(int)by&&cy<=(int)(by+colH); };

        if (s_optView == 0) {
            // ================= Main options view =================
            IggyRenderGLES::Instance().DrawCenteredMinecraftFont(100.0f, "Options", 0xFFFFFFFF, 6.0f, true);

            int curRD   = IggyRenderGLES::VRGetViewDistance();
            int curDiff = IggyRenderGLES::VRGetDifficulty();
            bool fancy  = IggyRenderGLES::VRGetFancyGraphics();

            // Left column: sub-screens + general settings
            IggyRenderGLES::Instance().DrawMinecraftButton(lX, bY0+0*colStep, colW, colH, "Music & Sounds", hovL(bY0+0*colStep), false, true);
            IggyRenderGLES::Instance().DrawMinecraftButton(lX, bY0+1*colStep, colW, colH, "Controls",       hovL(bY0+1*colStep), false, true);
            IggyRenderGLES::Instance().DrawMinecraftButton(lX, bY0+2*colStep, colW, colH, "Video Settings", hovL(bY0+2*colStep), false, true);

            static const char* s_diffNames[] = { "Peaceful", "Easy", "Normal", "Hard" };
            char diffBuf[64]; snprintf(diffBuf, sizeof(diffBuf), "Difficulty: %s", s_diffNames[curDiff & 3]);
            IggyRenderGLES::Instance().DrawMinecraftButton(lX, bY0+3*colStep, colW, colH, diffBuf, hovL(bY0+3*colStep), false, true);

            char fancyBuf[64]; snprintf(fancyBuf, sizeof(fancyBuf), "Fancy Graphics: %s", fancy ? "ON" : "OFF");
            IggyRenderGLES::Instance().DrawMinecraftButton(lX, bY0+4*colStep, colW, colH, fancyBuf, hovL(bY0+4*colStep), false, true);

            IggyRenderGLES::Instance().DrawMinecraftButton(lX, bY0+6*colStep, colW, colH, "Done", hovL(bY0+6*colStep), false, true);

            // Right column: render distance quick-select
            { float hw = IggyRenderGLES::Instance().GetMinecraftStringWidth("Render Distance", 2.0f);
              IggyRenderGLES::Instance().DrawMinecraftFont(rX + (colW - hw) * 0.5f, bY0 - 30.0f, "Render Distance", 0xFFCCCCCC, 2.0f, true); }
            static const char* s_rdLabels[] = { "Far (256 blocks)", "Normal (128 blocks)", "Short (64 blocks)", "Tiny (32 blocks)" };
            for (int rd = 0; rd < 4; ++rd) {
                bool sel   = (curRD == rd);
                bool hovRd = hovR(bY0 + rd * colStep);
                IggyRenderGLES::Instance().DrawMinecraftButton(rX, bY0 + rd * colStep, colW, colH,
                    s_rdLabels[rd], hovRd || sel, sel, true);
            }

            if (bridge.m_justClicked) {
                if (hovL(bY0+0*colStep)) s_optView = 2; // Music & Sounds
                if (hovL(bY0+1*colStep)) s_optView = 3; // Controls
                if (hovL(bY0+2*colStep)) s_optView = 1; // Video Settings
                if (hovL(bY0+3*colStep)) { IggyRenderGLES::VRSetDifficulty((curDiff + 1) & 3); IggyRenderGLES::VRSaveOptions(); }
                if (hovL(bY0+4*colStep)) { IggyRenderGLES::VRSetFancyGraphics(!fancy);          IggyRenderGLES::VRSaveOptions(); }
                if (hovL(bY0+6*colStep)) { g_pendingUIScene = (int)eUIScene_MainMenu; g_pendingUISceneSet = true; }
                for (int rd = 0; rd < 4; ++rd) {
                    if (hovR(bY0 + rd * colStep)) { IggyRenderGLES::VRSetViewDistance(rd); IggyRenderGLES::VRSaveOptions(); break; }
                }
            }
        } else if (s_optView == 1) {
            // ================= Video Settings =================
            IggyRenderGLES::Instance().DrawCenteredMinecraftFont(100.0f, "Video Settings", 0xFFFFFFFF, 6.0f, true);

            int curRD  = IggyRenderGLES::VRGetViewDistance();
            bool fancy = IggyRenderGLES::VRGetFancyGraphics();
            static const char* s_rdShort[] = { "Far", "Normal", "Short", "Tiny" };

            char rdBuf[64]; snprintf(rdBuf, sizeof(rdBuf), "Render Distance: %s", s_rdShort[curRD & 3]);
            IggyRenderGLES::Instance().DrawMinecraftButton(lX, bY0+0*colStep, colW, colH, rdBuf, hovL(bY0+0*colStep), false, true);

            char fancyBuf2[64]; snprintf(fancyBuf2, sizeof(fancyBuf2), "Fancy Graphics: %s", fancy ? "ON" : "OFF");
            IggyRenderGLES::Instance().DrawMinecraftButton(lX, bY0+1*colStep, colW, colH, fancyBuf2, hovL(bY0+1*colStep), false, true);

            IggyRenderGLES::Instance().DrawMinecraftButton(lX, bY0+3*colStep, colW, colH, "Back", hovL(bY0+3*colStep), false, true);

            if (bridge.m_justClicked) {
                if (hovL(bY0+0*colStep)) { IggyRenderGLES::VRSetViewDistance((curRD + 1) & 3); IggyRenderGLES::VRSaveOptions(); }
                if (hovL(bY0+1*colStep)) { IggyRenderGLES::VRSetFancyGraphics(!fancy);           IggyRenderGLES::VRSaveOptions(); }
                if (hovL(bY0+3*colStep)) s_optView = 0;
            }
        } else if (s_optView == 2) {
            // ================= Music & Sounds =================
            IggyRenderGLES::Instance().DrawCenteredMinecraftFont(100.0f, "Music & Sounds", 0xFFFFFFFF, 6.0f, true);

            int music = IggyRenderGLES::VRGetMusicVolume();
            int sound = IggyRenderGLES::VRGetSoundVolume();
            static const char* s_volNames[] = { "0%", "25%", "50%", "75%", "100%" };

            int mi = music < 0 ? 0 : (music > 4 ? 4 : music);
            int si = sound < 0 ? 0 : (sound > 4 ? 4 : sound);
            char musBuf[64]; snprintf(musBuf, sizeof(musBuf), "Music: %s", s_volNames[mi]);
            IggyRenderGLES::Instance().DrawMinecraftButton(lX, bY0+0*colStep, colW, colH, musBuf, hovL(bY0+0*colStep), false, true);

            char sndBuf[64]; snprintf(sndBuf, sizeof(sndBuf), "Sound: %s", s_volNames[si]);
            IggyRenderGLES::Instance().DrawMinecraftButton(lX, bY0+1*colStep, colW, colH, sndBuf, hovL(bY0+1*colStep), false, true);

            IggyRenderGLES::Instance().DrawMinecraftButton(lX, bY0+3*colStep, colW, colH, "Back", hovL(bY0+3*colStep), false, true);

            if (bridge.m_justClicked) {
                if (hovL(bY0+0*colStep)) { IggyRenderGLES::VRSetMusicVolume((music + 1) % 5); IggyRenderGLES::VRSaveOptions(); }
                if (hovL(bY0+1*colStep)) { IggyRenderGLES::VRSetSoundVolume((sound + 1) % 5); IggyRenderGLES::VRSaveOptions(); }
                if (hovL(bY0+3*colStep)) s_optView = 0;
            }
        } else {
            // ================= Controls (VR reference) =================
            IggyRenderGLES::Instance().DrawCenteredMinecraftFont(100.0f, "Controls", 0xFFFFFFFF, 6.0f, true);

            static const char* s_controls[] = {
                "Right Trigger  -  Break / Attack",
                "Left Trigger   -  Place / Use",
                "A (right)      -  Jump / Fly up",
                "B (right)      -  Drop item / Back",
                "X (left)       -  Crafting (2x2)",
                "Y (left)       -  Inventory",
                "Left Grip      -  Sneak / Fly down",
                "Right Grip     -  Sprint",
                "Left Stick     -  Move",
                "Right Stick X  -  Turn",
                "Right Stick Y  -  Hotbar slot",
                "Stick Click    -  Sprint / Recenter UI",
                "Menu (left)    -  Pause",
            };
            float ty = bY0;
            for (size_t ci = 0; ci < sizeof(s_controls)/sizeof(s_controls[0]); ++ci) {
                IggyRenderGLES::Instance().DrawMinecraftFont(lX, ty, s_controls[ci], 0xFFE8E8E8, 3.0f, false);
                ty += 56.0f;
            }

            IggyRenderGLES::Instance().DrawMinecraftButton(lX, bY0+6*colStep, colW, colH, "Back", hovL(bY0+6*colStep), false, true);
            if (bridge.m_justClicked && hovL(bY0+6*colStep)) s_optView = 0;
        }
        drawCursor();
        IggyRenderGLES::Instance().Flush();
        return;
    }

    // ---- Join Server / Multiplayer ----
    if (f->documentClass.find("JoinMenu") != std::string::npos || f->swfName.find("JoinMenu") != std::string::npos) {
        IggyRenderGLES::Instance().DrawPanoramaBackground();
        IggyRenderGLES::Instance().DrawMinecraftLogo((1920.0f - 822.0f) * 0.5f, 30.0f);
        IggyRenderGLES::Instance().DrawCenteredMinecraftFont(190.0f, "Join Game", 0xFFFFFFFF, 2.5f, true);
        const float panW = 700.0f, panH = 580.0f;
        IggyRenderGLES::Instance().DrawMinecraftPanel((1920.0f - panW) * 0.5f, 230.0f, panW, panH, 210);
        drawScaledObjects();
        drawCursor();
        IggyRenderGLES::Instance().Flush();
        return;
    }

    // ---- Generic fallback: unknown SWF — dark background so elements are visible ----
    IggyRenderGLES::Instance().DrawRect(0.0f, 0.0f, 1920.0f, 1080.0f, 0xBB000000);
    drawScaledObjects();
    drawCursor();
    IggyRenderGLES::Instance().Flush();
}

RADEXPFUNC void RADEXPLINK IggyPlayerDrawTile(Iggy *f, S32 x0, S32 y0, S32 x1, S32 y1, S32 padding) {}
RADEXPFUNC void RADEXPLINK IggyPlayerDrawTilesStart(Iggy *f) {}
RADEXPFUNC void RADEXPLINK IggyPlayerDrawTilesEnd(Iggy *f) {}

RADEXPFUNC IggyValuePath * RADEXPLINK IggyPlayerRootPath(Iggy *f) {
    if (!f) return nullptr;
    return &f->rootPath;
}

RADEXPFUNC rrbool RADEXPLINK IggyValuePathMakeNameRef(IggyValuePath *result, IggyValuePath *parent, char const *text_utf8) {
    if (!result) return 0;
    result->f = parent ? parent->f : nullptr;
    result->parent = parent;
    result->name = 0;
    result->index = 0;
    result->type = 0;

    std::string name = text_utf8 ? text_utf8 : "";
    if (parent && parent->f) {
        Iggy* player = parent->f;
        auto it = player->displayObjects.find(name);
        if (it != player->displayObjects.end()) {
            result->ref = (void*)it->second.get();
            return 1;
        }

        if (parent->ref) {
            IggyDisplayObject* pParent = (IggyDisplayObject*)parent->ref;
            auto itChild = pParent->children.find(name);
            if (itChild != pParent->children.end()) {
                result->ref = (void*)itChild->second.get();
                return 1;
            }
        }

        // Dynamically instantiate child display object if not explicitly placed in root tags
        auto dynamicObj = std::make_shared<IggyDisplayObject>();
        dynamicObj->name = name;
        dynamicObj->width = 400.0f;
        dynamicObj->height = 40.0f;
        dynamicObj->visible = true;
        dynamicObj->enabled = true;
        dynamicObj->alpha = 1.0f;

        IggyDisplayObject* pParent = parent->ref ? (IggyDisplayObject*)parent->ref : nullptr;

        // Position based on scene context
        if (player->documentClass == "fourj.documents.SaveMessage") {
            if (name == "Description") {
                dynamicObj->x = 400.0f;
                dynamicObj->y = 250.0f;
                dynamicObj->width = 480.0f;
                dynamicObj->height = 160.0f;
            } else if (name == "Confirm") {
                dynamicObj->x = 440.0f;
                dynamicObj->y = 430.0f;
                dynamicObj->width = 400.0f;
                dynamicObj->height = 40.0f;
                dynamicObj->buttonId = 0;
            }
        } else if (player->documentClass.find("DeathMenu") != std::string::npos || player->swfName.find("DeathMenu") != std::string::npos) {
            if (name == "Respawn") {
                dynamicObj->x = 710.0f;
                dynamicObj->y = 460.0f;
                dynamicObj->width = 500.0f;
                dynamicObj->height = 54.0f;
                dynamicObj->buttonId = 0;
            } else if (name == "ExitGame") {
                dynamicObj->x = 710.0f;
                dynamicObj->y = 540.0f;
                dynamicObj->width = 500.0f;
                dynamicObj->height = 54.0f;
                dynamicObj->buttonId = 1;
            } else if (name == "Title") {
                dynamicObj->x = 660.0f;
                dynamicObj->y = 330.0f;
                dynamicObj->width = 600.0f;
                dynamicObj->height = 50.0f;
            }
        } else if (player->documentClass == "fourj.documents.MainMenu" || name.find("Button") == 0) {
            int btnIdx = -1;
            if (name == "Button1") btnIdx = 0;
            else if (name == "Button2") btnIdx = 1;
            else if (name == "Button3") btnIdx = 2;
            else if (name == "Button4") btnIdx = 3;
            else if (name == "Button5") btnIdx = 4;
            else if (name == "Button6") btnIdx = 5;

            if (btnIdx >= 0) {
                if (player->documentClass.find("Pause") != std::string::npos || player->swfName.find("Pause") != std::string::npos) {
                    dynamicObj->x = 623.0f;
                    dynamicObj->y = 330.0f + btnIdx * 75.0f;
                    dynamicObj->width = 674.0f;
                    dynamicObj->height = 54.0f;
                    dynamicObj->buttonId = btnIdx;
                } else if (player->documentClass.find("Settings") != std::string::npos || player->swfName.find("Settings") != std::string::npos) {
                    dynamicObj->x = 623.0f;
                    dynamicObj->y = 280.0f + btnIdx * 75.0f;
                    dynamicObj->width = 674.0f;
                    dynamicObj->height = 54.0f;
                    dynamicObj->buttonId = btnIdx;
                } else {
                    // MainMenu — button column anchored to the bottom half of the quad
                    dynamicObj->x = 623.0f;
                    dynamicObj->y = 560.0f + btnIdx * 78.0f;
                    dynamicObj->width = 674.0f;
                    dynamicObj->height = 54.0f;
                    dynamicObj->buttonId = btnIdx;
                }
            }
        } else if (name == "MainPanel" && (player->documentClass.find("Crafting") != std::string::npos || player->swfName.find("Crafting") != std::string::npos ||
                                           player->documentClass.find("Inventory") != std::string::npos || player->swfName.find("Inventory") != std::string::npos)) {
            dynamicObj->x = 240.0f;
            dynamicObj->y = 70.0f;
            dynamicObj->width = 800.0f;
            dynamicObj->height = 570.0f;
        } else if (name == "CraftingHSlots") {
            dynamicObj->x = 270.0f;
            dynamicObj->y = 155.0f;
            dynamicObj->width = 360.0f;
            dynamicObj->height = 40.0f;
        } else if (name == "Inventory" || name == "inventoryList") {
            dynamicObj->x = 270.0f;
            dynamicObj->y = 380.0f;
            dynamicObj->width = 360.0f;
            dynamicObj->height = 120.0f;
        } else if (name == "HotBar" || name == "hotbarList") {
            dynamicObj->x = 270.0f;
            dynamicObj->y = 515.0f;
            dynamicObj->width = 360.0f;
            dynamicObj->height = 40.0f;
        } else if (name == "armorList") {
            dynamicObj->x = 280.0f;
            dynamicObj->y = 130.0f;
            dynamicObj->width = 40.0f;
            dynamicObj->height = 180.0f;
        } else if (name == "MainPanel" && (player->documentClass.find("CreateWorld") != std::string::npos || player->swfName.find("CreateWorld") != std::string::npos)) {
            dynamicObj->x = 396.0f;
            dynamicObj->y = 148.0f;
            dynamicObj->width = 500.0f;
            dynamicObj->height = 460.0f;
        } else if ((player->documentClass.find("CreateWorld") != std::string::npos || player->swfName.find("CreateWorld") != std::string::npos) ||
                   (pParent && pParent->name == "MainPanel")) {
            if (name == "WorldName") {
                dynamicObj->x = 26.0f; dynamicObj->y = 20.0f; dynamicObj->width = 300.0f; dynamicObj->height = 24.0f;
            } else if (name == "EditWorldName" || name == "WorldNameEdit") {
                dynamicObj->x = 27.0f; dynamicObj->y = 48.0f; dynamicObj->width = 440.0f; dynamicObj->height = 40.0f;
                dynamicObj->className = "fourj.TextInput.FJ_TextInput_Normal";
            } else if (name == "GameModeToggle") {
                dynamicObj->x = 26.0f; dynamicObj->y = 100.0f; dynamicObj->width = 440.0f; dynamicObj->height = 40.0f;
                dynamicObj->className = "fourj.Buttons.FJ_MenuButton_Normal";
            } else if (name == "Difficulty") {
                dynamicObj->x = 26.0f; dynamicObj->y = 152.0f; dynamicObj->width = 440.0f; dynamicObj->height = 40.0f;
                dynamicObj->className = "fourj.FJ_Slider";
            } else if (name == "TexturePackSelector") {
                dynamicObj->x = 26.0f; dynamicObj->y = 204.0f; dynamicObj->width = 440.0f; dynamicObj->height = 40.0f;
                dynamicObj->className = "fourj.listClasses.FJ_TexturePackList";
            } else if (name == "CheckboxOnline") {
                dynamicObj->x = 28.0f; dynamicObj->y = 256.0f; dynamicObj->width = 400.0f; dynamicObj->height = 30.0f;
                dynamicObj->className = "fourj.Checkbox.FJ_CheckBox_Normal";
            } else if (name == "MoreOptions") {
                dynamicObj->x = 26.0f; dynamicObj->y = 298.0f; dynamicObj->width = 440.0f; dynamicObj->height = 40.0f;
                dynamicObj->className = "fourj.Buttons.FJ_MenuButton_Normal";
            } else if (name == "NewWorld") {
                dynamicObj->x = 26.0f; dynamicObj->y = 350.0f; dynamicObj->width = 440.0f; dynamicObj->height = 40.0f;
                dynamicObj->className = "fourj.Buttons.FJ_MenuButton_Normal";
            }
        } else if (name == "SavesList") {
            dynamicObj->x = 160.0f;
            dynamicObj->y = 268.0f;
            dynamicObj->width = 410.0f;
            dynamicObj->height = 320.0f;
        } else if (name == "JoinList") {
            dynamicObj->x = 665.0f;
            dynamicObj->y = 268.0f;
            dynamicObj->width = 410.0f;
            dynamicObj->height = 320.0f;
        } else if (name == "SavesListTitle") {
            dynamicObj->x = 160.0f;
            dynamicObj->y = 238.0f;
            dynamicObj->width = 410.0f;
            dynamicObj->height = 30.0f;
            dynamicObj->label = L"Rozpocznij gre";
            dynamicObj->className = "fourj.Labels.FJ_Label_Black";
        } else if (name == "JoinListTitle") {
            dynamicObj->x = 665.0f;
            dynamicObj->y = 238.0f;
            dynamicObj->width = 410.0f;
            dynamicObj->height = 30.0f;
            dynamicObj->label = L"Dolacz do gry";
            dynamicObj->className = "fourj.Labels.FJ_Label_Black";
        } else if (name == "NoGames") {
            dynamicObj->x = 665.0f;
            dynamicObj->y = 370.0f;
            dynamicObj->width = 410.0f;
            dynamicObj->height = 40.0f;
            dynamicObj->label = L"Nie znaleziono gier";
            dynamicObj->className = "fourj.Labels.FJ_Label_BigBlack";
        }

        player->displayObjects[name] = dynamicObj;
        if (parent->ref) {
            ((IggyDisplayObject*)parent->ref)->children[name] = dynamicObj;
        }
        result->ref = (void*)dynamicObj.get();
        return 1;
    }

    result->ref = nullptr;
    return 1;
}

RADEXPFUNC IggyName RADEXPLINK IggyPlayerCreateFastName(Iggy *f, IggyUTF16 const *name, S32 len) {
    if (!name) return 0;
    std::string str;
    const wchar_t* wstr = (const wchar_t*)name;
    size_t length = (len >= 0) ? (size_t)len : wcslen(wstr);
    for (size_t i = 0; i < length; i++) {
        wchar_t wc = wstr[i];
        if (wc < 0x80) {
            str.push_back((char)wc);
        } else {
            str.push_back('?');
        }
    }
    return RegisterFastNameString(str);
}

RADEXPFUNC IggyName RADEXPLINK IggyPlayerCreateFastNameUTF8(Iggy *f, char const *name, S32 len) {
    if (!name) return 0;
    std::string str = (len >= 0) ? std::string(name, len) : std::string(name);
    return RegisterFastNameString(str);
}

RADEXPFUNC IggyResult RADEXPLINK IggyValueGetF64RS(IggyValuePath *var, IggyName sub_name, char const *sub_name_utf8, F64 *result) {
    if (!result) return (IggyResult)0;
    *result = 0.0;

    std::string prop;
    if (sub_name_utf8 && sub_name_utf8[0]) prop = sub_name_utf8;
    else if (sub_name) prop = FastNameToString(sub_name);

    if (var && var->ref) {
        IggyDisplayObject* obj = (IggyDisplayObject*)var->ref;
        if (prop == "x") *result = obj->x;
        else if (prop == "y") *result = obj->y;
        else if (prop == "width") *result = obj->width;
        else if (prop == "height") *result = obj->height;
        else if (prop == "alpha") *result = obj->alpha;
    }
    return (IggyResult)0;
}

RADEXPFUNC IggyResult RADEXPLINK IggyValueGetBooleanRS(IggyValuePath *var, IggyName sub_name, char const *sub_name_utf8, rrbool *result) {
    if (!result) return (IggyResult)0;
    *result = 1;

    std::string prop;
    if (sub_name_utf8 && sub_name_utf8[0]) prop = sub_name_utf8;
    else if (sub_name) prop = FastNameToString(sub_name);

    if (var && var->ref) {
        IggyDisplayObject* obj = (IggyDisplayObject*)var->ref;
        if (prop == "visible") *result = obj->visible ? 1 : 0;
        else if (prop == "enabled") *result = obj->enabled ? 1 : 0;
    }
    return (IggyResult)0;
}

RADEXPFUNC rrbool RADEXPLINK IggyValueSetBooleanRS(IggyValuePath *var, IggyName sub_name, char const *sub_name_utf8, rrbool value) {
    std::string prop;
    if (sub_name_utf8 && sub_name_utf8[0]) prop = sub_name_utf8;
    else if (sub_name) prop = FastNameToString(sub_name);

    if (var && var->ref) {
        IggyDisplayObject* obj = (IggyDisplayObject*)var->ref;
        if (prop == "visible") obj->visible = (value != 0);
        else if (prop == "enabled") obj->enabled = (value != 0);
    }
    return 1;
}

RADEXPFUNC IggyResult RADEXPLINK IggyPlayerCallMethodRS(Iggy *f, IggyDataValue *result, IggyValuePath *target, IggyName methodname, S32 numargs, IggyDataValue *args) {
    std::string methodName = FastNameToString(methodname);
    IggyDisplayObject* obj = target && target->ref ? (IggyDisplayObject*)target->ref : (f ? f->rootObject.get() : nullptr);
    const char* objName = obj ? obj->name.c_str() : "root";

    if (methodName == "Init") {
        if (obj && numargs >= 1) {
            if (args[0].type == IGGY_DATATYPE_string_UTF16 && args[0].string16.string) {
                obj->label = std::wstring((const wchar_t*)args[0].string16.string, args[0].string16.length);
                if (numargs >= 2 && args[1].type == IGGY_DATATYPE_number) {
                    obj->buttonId = (int)args[1].number;
                    obj->controlId = (int)args[1].number;
                }
            } else if (args[0].type == IGGY_DATATYPE_number) {
                obj->buttonId = (int)args[0].number;
                obj->controlId = (int)args[0].number;
            }
        }
    } else if (methodName == "SetLabel") {
        if (obj && numargs >= 1) {
            if (args[0].type == IGGY_DATATYPE_string_UTF16 && args[0].string16.string) {
                obj->label = std::wstring((const wchar_t*)args[0].string16.string, args[0].string16.length);
            }
        }
    } else if (methodName == "GetLabel") {
        if (obj && result) {
            result->type = IGGY_DATATYPE_string_UTF16;
            result->string16.string = (IggyUTF16*)obj->label.c_str();
            result->string16.length = (S32)obj->label.length();
        }
    } else if (methodName == "EnableButton") {
        if (obj && numargs >= 1) {
            obj->enabled = args[0].boolval;
        }
    } else if (methodName == "SetOpacity" || methodName == "SetAlpha" || methodName == "SetControlAlpha") {
        if (obj && numargs >= 1) {
            obj->alpha = (float)args[0].number;
        }
    } else if (methodName == "RemoveObject") {
        if (obj) {
            obj->visible = false;
        }
    } else if (methodName == "SetToolTip") {
        if (numargs >= 3 && f) {
            int tipId = (int)args[0].number;
            std::wstring tipLabel;
            if (args[1].type == IGGY_DATATYPE_string_UTF16 && args[1].string16.string) {
                tipLabel = std::wstring((const wchar_t*)args[1].string16.string, args[1].string16.length);
            }
            bool show = args[2].boolval;
            static const char* s_tooltipNames[11] = {
                "Button_A", "Button_B", "Button_X", "Button_Y",
                "Button_LT", "Button_RightTrigger", "Button_LeftBumper", "Button_RightBumper",
                "Button_LeftStick", "Button_RightStick", "Button_Select"
            };
            if (tipId >= 0 && tipId < 11) {
                auto it = f->displayObjects.find(s_tooltipNames[tipId]);
                if (it != f->displayObjects.end()) {
                    it->second->label = tipLabel;
                    it->second->visible = show && !tipLabel.empty();
                }
            }
        }
    } else if (methodName == "SetFocus") {
        if (f && numargs >= 1) {
            int focusId = (int)args[0].number;
            f->focusedButtonIndex = focusId;
            for (auto& pair : f->displayObjects) {
                if (pair.second->buttonId >= 0 && pair.second->name.find("item_") == std::string::npos) {
                    pair.second->isSelected = (pair.second->buttonId == focusId);
                }
            }
        }
    } else if (methodName == "addNewItem") {
        if (obj && numargs >= 2) {
            std::wstring itemLabel;
            if (args[0].type == IGGY_DATATYPE_string_UTF16 && args[0].string16.string) {
                itemLabel = std::wstring((const wchar_t*)args[0].string16.string, args[0].string16.length);
            } else if (args[0].type == IGGY_DATATYPE_string_UTF8 && args[0].string8.string) {
                std::string s8(args[0].string8.string, args[0].string8.length);
                itemLabel = std::wstring(s8.begin(), s8.end());
            }
            int childData = (int)args[1].number;

            int itemIdx = (int)obj->children.size();
            std::string itemName = "item_" + std::to_string(itemIdx);
            auto itemObj = std::make_shared<IggyDisplayObject>();
            itemObj->name = itemName;
            itemObj->className = "fourj.Buttons.FJ_MenuButton_Normal";
            itemObj->label = itemLabel;
            itemObj->controlId = (obj->controlId >= 0) ? obj->controlId : obj->buttonId;
            itemObj->childId = childData;
            itemObj->buttonId = childData;
            itemObj->x = 0.0f;
            itemObj->y = itemIdx * 46.0f;
            itemObj->width = 410.0f;
            itemObj->height = 40.0f;
            itemObj->depth = 100 + itemIdx;
            itemObj->visible = true;
            itemObj->enabled = true;
            itemObj->alpha = 1.0f;
            if (itemIdx == 0) {
                itemObj->isSelected = true;
                itemObj->currentLabel = "Active_Selected";
            }
            obj->children[itemName] = itemObj;
            if (f) {
                f->displayObjects[obj->name + "." + itemName] = itemObj;
            }
            __android_log_print(ANDROID_LOG_INFO, LOG_TAG, "[IGGY] addNewItem '%ls' (childId=%d, controlId=%d) on %s at pos (%.1f, %.1f)",
                                itemLabel.c_str(), childData, itemObj->controlId, obj->name.c_str(), obj->x + itemObj->x, obj->y + itemObj->y);
        }
    } else if (methodName == "removeAllItems") {
        if (obj) {
            obj->children.clear();
            __android_log_print(ANDROID_LOG_INFO, LOG_TAG, "[IGGY] removeAllItems on %s", obj->name.c_str());
        }
    } else if (methodName == "SetButtonLabel") {
        if (obj && numargs >= 2 && args[0].type == IGGY_DATATYPE_number) {
            int itemIdx = (int)args[0].number;
            std::string itemName = "item_" + std::to_string(itemIdx);
            auto it = obj->children.find(itemName);
            if (it != obj->children.end()) {
                if (args[1].type == IGGY_DATATYPE_string_UTF16 && args[1].string16.string) {
                    it->second->label = std::wstring((const wchar_t*)args[1].string16.string, args[1].string16.length);
                } else if (args[1].type == IGGY_DATATYPE_string_UTF8 && args[1].string8.string) {
                    std::string s8(args[1].string8.string, args[1].string8.length);
                    it->second->label = std::wstring(s8.begin(), s8.end());
                }
            }
        }
    } else if (methodName == "HighlightItem") {
        if (obj && numargs >= 1 && args[0].type == IGGY_DATATYPE_number) {
            int selIdx = (int)args[0].number;
            for (auto& pair : obj->children) {
                pair.second->isSelected = (pair.second->childId == selIdx);
                if (pair.second->isSelected) {
                    pair.second->currentLabel = "Active_Selected";
                } else {
                    pair.second->currentLabel = "Active_Unselected";
                }
            }
        }
    } else if (methodName == "RemoveItem") {
        if (obj && numargs >= 1 && args[0].type == IGGY_DATATYPE_number) {
            int itemIdx = (int)args[0].number;
            std::string itemName = "item_" + std::to_string(itemIdx);
            obj->children.erase(itemName);
        }
    } else if (methodName == "SetChecked") {
        if (obj && numargs >= 1) {
            obj->isSelected = args[0].boolval;
        }
    } else if (methodName == "GetChecked") {
        if (obj && result) {
            result->type = IGGY_DATATYPE_boolean;
            result->boolval = obj->isSelected;
        }
    } else if (methodName == "gotoAndStop" || methodName == "gotoAndPlay") {
        if (obj && numargs >= 1) {
            if (args[0].type == IGGY_DATATYPE_string_UTF16 && args[0].string16.string) {
                std::wstring wLabel((const wchar_t*)args[0].string16.string, args[0].string16.length);
                std::string sLabel(wLabel.begin(), wLabel.end());
                obj->currentLabel = sLabel;
                if (sLabel == "Active_Selected") obj->isSelected = true;
                else if (sLabel == "Active_Unselected") obj->isSelected = false;
            } else if (args[0].type == IGGY_DATATYPE_number) {
                obj->currentFrame = (int)args[0].number;
            }
        }
    } else if (methodName == "UpdateLayout") {
        if (f && (f->documentClass.find("ToolTips") != std::string::npos || f->swfName.find("ToolTips") != std::string::npos)) {
            float curX = 60.0f;
            float curY = 665.0f;
            static const char* s_orderedTips[11] = {
                "Button_A", "Button_Select", "Button_B", "Button_X", "Button_Y",
                "Button_LeftBumper", "Button_RightBumper", "Button_LT", "Button_RightTrigger",
                "Button_LeftStick", "Button_RightStick"
            };
            for (int i = 0; i < 11; ++i) {
                auto it = f->displayObjects.find(s_orderedTips[i]);
                if (it != f->displayObjects.end() && it->second->visible && !it->second->label.empty()) {
                    it->second->x = curX;
                    it->second->y = curY;
                    std::string labelStr = WStringToCleanAscii(it->second->label);
                    float tipWidth = 28.0f + 8.0f + (float)labelStr.length() * 16.0f + 20.0f;
                    curX += tipWidth;
                }
            }
        }
    } else if (methodName == "LoadHud") {
        if (f) {
            f->hudLoaded = true;
        }
    } else if (methodName == "SetGamertag") {
        if (f && numargs >= 1 && args[0].type == IGGY_DATATYPE_string_UTF16 && args[0].string16.string) {
            f->hudGamertag = std::wstring((const wchar_t*)args[0].string16.string, args[0].string16.length);
        }
    } else if (methodName == "SetActiveSlot") {
        if (f && numargs >= 1) {
            f->hudActiveSlot = (int)args[0].number;
        }
    } else if (methodName == "SetHealth") {
        if (f && numargs >= 1) {
            f->hudHealth = (float)args[0].number;
            if (numargs >= 2) f->hudMaxHealth = (float)args[1].number;
        }
    } else if (methodName == "SetHealthAbsorb") {
        if (f && numargs >= 1) {
            f->hudAbsorption = (float)args[0].number;
        }
    } else if (methodName == "ShowArmour") {
        if (f && numargs >= 1) {
            f->hudShowArmour = args[0].boolval;
        }
    } else if (methodName == "SetRidingHorse") {
        if (f && numargs >= 1) {
            f->hudRidingHorse = args[0].boolval;
        }
    } else if (methodName == "ShowHorseHealth") {
        if (f && numargs >= 1) {
            f->hudShowHorseHealth = args[0].boolval;
            if (numargs >= 2) f->hudHorseHealth = (float)args[1].number;
        }
    } else if (methodName == "SetFood") {
        if (f && numargs >= 1) {
            f->hudFood = (int)args[0].number;
        }
    } else if (methodName == "SetFoodSaturationLevel") {
        if (f && numargs >= 1) {
            f->hudSaturation = (float)args[0].number;
        }
    } else if (methodName == "ShowAir") {
        if (f && numargs >= 1) {
            f->hudShowAir = args[0].boolval;
        }
    } else if (methodName == "SetDragonLabel") {
        if (f) {
            if (numargs >= 1 && args[0].type == IGGY_DATATYPE_string_UTF16 && args[0].string16.string) {
                f->hudDragonLabel = std::wstring((const wchar_t*)args[0].string16.string, args[0].string16.length);
                f->hudDragonVisible = true;
            } else {
                f->hudDragonLabel.clear();
                f->hudDragonVisible = false;
            }
        }
    } else if (methodName == "SetSelectedLabel") {
        if (f && numargs >= 1 && args[0].type == IGGY_DATATYPE_string_UTF16 && args[0].string16.string) {
            f->hudSelectedLabel = std::wstring((const wchar_t*)args[0].string16.string, args[0].string16.length);
        }
    } else if (methodName == "EnableCheckBox") {
        if (obj && numargs >= 1) {
            obj->enabled = args[0].boolval;
        }
    } else if (methodName == "addPack") {
        if (obj && numargs >= 1) {
            std::wstring packLabel;
            if (args[0].type == IGGY_DATATYPE_string_UTF16 && args[0].string16.string) {
                packLabel = std::wstring((const wchar_t*)args[0].string16.string, args[0].string16.length);
            } else if (args[0].type == IGGY_DATATYPE_string_UTF8 && args[0].string8.string) {
                std::string s8(args[0].string8.string, args[0].string8.length);
                packLabel = std::wstring(s8.begin(), s8.end());
            }
            int packIdx = (int)obj->children.size();
            std::string itemName = "item_" + std::to_string(packIdx);
            auto itemObj = std::make_shared<IggyDisplayObject>();
            itemObj->name = itemName;
            itemObj->label = packLabel;
            itemObj->controlId = (obj->controlId >= 0) ? obj->controlId : obj->buttonId;
            itemObj->childId = (numargs >= 2) ? (int)args[1].number : packIdx;
            itemObj->buttonId = itemObj->childId;
            itemObj->x = 0.0f;
            itemObj->y = packIdx * 46.0f;
            itemObj->width = 410.0f;
            itemObj->height = 40.0f;
            itemObj->depth = 100 + packIdx;
            itemObj->visible = true;
            itemObj->enabled = true;
            itemObj->alpha = 1.0f;
            if (packIdx == 0) itemObj->isSelected = true;
            obj->children[itemName] = itemObj;
            if (f) f->displayObjects[obj->name + "." + itemName] = itemObj;
        }
    } else if (methodName == "SetTextureName") {
        if (obj && numargs >= 1) {
            if (args[0].type == IGGY_DATATYPE_string_UTF16 && args[0].string16.string) {
                obj->textureName = std::wstring((const wchar_t*)args[0].string16.string, args[0].string16.length);
            }
        }
    } else if (methodName == "SelectSlot") {
        if (obj && numargs >= 1) {
            obj->selectedSlotIndex = (int)args[0].number;
            for (auto& pair : obj->children) {
                pair.second->isSelected = (pair.second->childId == obj->selectedSlotIndex);
            }
        }
    } else if (methodName == "setProgress") {
        if (obj && numargs >= 1) {
            obj->progressValue = (float)args[0].number;
            if (obj->progressValue > 1.0f && obj->progressValue <= 100.0f) {
                obj->progressValue /= 100.0f;
            }
        }
    } else if (methodName == "SetSafeZone" ||
               methodName == "DoHorizontalResizeCheck" ||
               methodName == "CheckLabelWidths" ||
               methodName == "ShowPanoramaDay" ||
               methodName == "SetABSwap" ||
               methodName == "SetIntroPlatform" ||
               methodName == "SlideLeft" ||
               methodName == "SlideRight" ||
               methodName == "SetFocusItem" ||
               methodName == "SetScrollPosition" ||
               methodName == "SetMaxItems" ||
               methodName == "SetListFocus" ||
               methodName == "LoseListFocus" ||
               methodName == "SetTouchFocus" ||
               methodName == "CanTouchTrigger" ||
               methodName == "SetAir" ||
               methodName == "SetExperience" ||
               methodName == "SetExperienceLevel" ||
               methodName == "HideHud" ||
               methodName == "ShowHud" ||
               methodName == "SetArmourValue" ||
               methodName == "SetHorseJumpCharge" ||
               methodName == "ShowHorseJumpCharge" ||
               methodName == "SetBossHealth" ||
               methodName == "ShowBossHealth") {
        // Known no-op methods
    } else {
        std::string unhandledKey = methodName + " on " + objName;
        if (g_loggedUnhandledMethods.find(unhandledKey) == g_loggedUnhandledMethods.end()) {
            g_loggedUnhandledMethods.insert(unhandledKey);
            __android_log_print(ANDROID_LOG_WARN, LOG_TAG, "[IGGY UNHANDLED] %s on %s", methodName.c_str(), objName);
        }
    }

    if (result && result->type == 0) {
        result->type = IGGY_DATATYPE_null;
    }
    return (IggyResult)0;
}

RADEXPFUNC void RADEXPLINK IggySetAS3ExternalFunctionCallbackUTF16(Iggy_AS3ExternalFunctionUTF16 *as3_external_function, void *user_callback_data) {
    g_as3ExternalCallback = as3_external_function;
    g_as3UserData = user_callback_data;
    __android_log_print(ANDROID_LOG_INFO, LOG_TAG, "[IGGY CALL] IggySetAS3ExternalFunctionCallbackUTF16(%p, %p)", as3_external_function, user_callback_data);
}

RADEXPFUNC void RADEXPLINK IggySetCustomDrawCallback(Iggy_CustomDrawCallback *custom_draw, void *user_callback_data) {
    g_customDrawCallback = custom_draw;
    g_customDrawUserData = user_callback_data;
    __android_log_print(ANDROID_LOG_INFO, LOG_TAG, "[IGGY CALL] IggySetCustomDrawCallback(%p, %p)", custom_draw, user_callback_data);
}
RADEXPFUNC void RADEXPLINK IggySetTextureSubstitutionCallbacks(Iggy_TextureSubstitutionCreateCallback *text_create, Iggy_TextureSubstitutionDestroyCallback *text_destroy, void *user_callback_data) {}
RADEXPFUNC void RADEXPLINK IggySetFontCachingCalculationBuffer(S32 max_chars, void *optional_temp_buffer, S32 optional_temp_buffer_size_in_bytes) {}

RADEXPFUNC void RADEXPLINK IggyFontInstallTruetypeUTF8(const void *truetype_storage, S32 ttc_index, const char *fontname, S32 namelen_in_bytes, U32 fontflags) {}
RADEXPFUNC void RADEXPLINK IggyFontInstallTruetypeFallbackCodepointUTF8(const char *fontname, S32 len, U32 fontflags, S32 fallback_codepoint) {}

RADEXPFUNC void RADEXPLINK IggyFontInstallBitmapUTF8(const IggyBitmapFontProvider *bmf, const char *fontname, S32 namelen_in_bytes, U32 fontflags) {
    std::string name = fontname ? fontname : "unknown";
    int numGlyphs = bmf ? bmf->num_glyphs : 0;
    __android_log_print(ANDROID_LOG_INFO, LOG_TAG, "[IGGY FONT] Registered bitmap font: %s (glyphs: %d, provider: %p)", name.c_str(), numGlyphs, bmf);
}

RADEXPFUNC void RADEXPLINK IggyFontRemoveUTF8(const char *fontname, S32 namelen_in_bytes, U32 fontflags) {
    __android_log_print(ANDROID_LOG_INFO, LOG_TAG, "[IGGY FONT] Removed font: %s", fontname ? fontname : "unknown");
}

RADEXPFUNC void RADEXPLINK IggyFontSetIndirectUTF8(const char *request_name, S32 request_namelen, U32 request_flags, const char *result_name, S32 result_namelen, U32 result_flags) {
    __android_log_print(ANDROID_LOG_INFO, LOG_TAG, "[IGGY FONT] Set indirect font: %s -> %s", request_name ? request_name : "", result_name ? result_name : "");
}

RADEXPFUNC void RADEXPLINK IggyMakeEventMouseMove(IggyEvent *event, S32 x, S32 y) {
    if (event) {
        event->type = IGGY_EVENTTYPE_MouseMove;
        event->x = x;
        event->y = y;
    }
}

RADEXPFUNC void RADEXPLINK IggyMakeEventKey(IggyEvent *event, IggyKeyevent event_type, IggyKeycode keycode, IggyKeyloc keyloc) {
    if (event) {
        event->type = (S32)event_type;
        event->flags = 0;
        event->x = 0;
        event->y = 0;
        event->keycode = (S32)keycode;
        event->keyloc = (S32)keyloc;
    }
}

RADEXPFUNC rrbool RADEXPLINK IggyPlayerDispatchEventRS(Iggy *player, IggyEvent *event, IggyEventResult *result) {
    if (!player || !event) return 1;

    // Process KeyDown events
    if (event->type == IGGY_EVENTTYPE_KeyDown || event->type == 12) {
        S32 keycode = event->keycode;
        __android_log_print(ANDROID_LOG_INFO, LOG_TAG, "[IGGY EVENT] KeyDown keycode=%d on movie '%s'", keycode, player->swfName.c_str());

        // 1. Check if there is an active list container with items (e.g. SavesList)
        IggyDisplayObject* activeList = nullptr;
        for (auto& pair : player->displayObjects) {
            if ((pair.second->name == "SavesList" || pair.second->name == "JoinList" ||
                 pair.second->className.find("ButtonList") != std::string::npos ||
                 pair.second->className.find("listClasses") != std::string::npos) &&
                !pair.second->children.empty()) {
                activeList = pair.second.get();
                break;
            }
        }

        if (activeList) {
            int curSel = 0;
            int totalItems = (int)activeList->children.size();
            for (auto& childPair : activeList->children) {
                if (childPair.second->isSelected) {
                    curSel = childPair.second->childId;
                    break;
                }
            }

            int newSel = curSel;
            if (keycode == 40 || keycode == 34) { // DOWN or PAGEDOWN
                if (curSel + 1 < totalItems) newSel = curSel + 1;
            } else if (keycode == 38 || keycode == 33) { // UP or PAGEUP
                if (curSel > 0) newSel = curSel - 1;
            }

            if (newSel != curSel) {
                for (auto& childPair : activeList->children) {
                    bool match = (childPair.second->childId == newSel);
                    childPair.second->isSelected = match;
                    childPair.second->currentLabel = match ? "Active_Selected" : "Active_Unselected";
                }
                // Notify C++ UIScene of focus change
                if (g_as3ExternalCallback) {
                    uint8_t callBuf[sizeof(IggyExternalFunctionCallUTF16) + sizeof(IggyDataValue) * 2];
                    memset(callBuf, 0, sizeof(callBuf));
                    IggyExternalFunctionCallUTF16* call = (IggyExternalFunctionCallUTF16*)callBuf;
                    const wchar_t fnName[] = L"handleFocusChange";
                    call->function_name.string = (IggyUTF16*)fnName;
                    call->function_name.length = (S32)wcslen(fnName);
                    call->num_arguments = 2;
                    call->arguments[0].type = IGGY_DATATYPE_number;
                    call->arguments[0].number = (double)(activeList->controlId >= 0 ? activeList->controlId : 0);
                    call->arguments[1].type = IGGY_DATATYPE_number;
                    call->arguments[1].number = (double)newSel;
                    g_as3ExternalCallback(g_as3UserData, player, call);
                }
            }

            if (keycode == 13 || keycode == 32) { // ENTER or SPACE (A button)
                std::string selItemName = "item_" + std::to_string(newSel);
                auto it = activeList->children.find(selItemName);
                if (it != activeList->children.end() && g_as3ExternalCallback) {
                    uint8_t callBuf[sizeof(IggyExternalFunctionCallUTF16) + sizeof(IggyDataValue) * 2];
                    memset(callBuf, 0, sizeof(callBuf));
                    IggyExternalFunctionCallUTF16* call = (IggyExternalFunctionCallUTF16*)callBuf;
                    const wchar_t fnName[] = L"handlePress";
                    call->function_name.string = (IggyUTF16*)fnName;
                    call->function_name.length = (S32)wcslen(fnName);
                    call->num_arguments = 2;
                    call->arguments[0].type = IGGY_DATATYPE_number;
                    call->arguments[0].number = (double)(it->second->controlId >= 0 ? it->second->controlId : activeList->controlId);
                    call->arguments[1].type = IGGY_DATATYPE_number;
                    call->arguments[1].number = (double)it->second->childId;
                    __android_log_print(ANDROID_LOG_INFO, LOG_TAG, "[IGGY KEY PRESS] Selected item %s (controlId=%.0f, childId=%.0f)",
                                        selItemName.c_str(), call->arguments[0].number, call->arguments[1].number);
                    g_as3ExternalCallback(g_as3UserData, player, call);
                }
            }
        } else {
            // General button list navigation (e.g. MainMenu buttons)
            std::vector<IggyDisplayObject*> buttons;
            for (auto& pair : player->displayObjects) {
                if (pair.second->buttonId >= 0 && pair.second->name.find("item_") == std::string::npos) {
                    buttons.push_back(pair.second.get());
                }
            }
            std::sort(buttons.begin(), buttons.end(), [](IggyDisplayObject* a, IggyDisplayObject* b) {
                return a->buttonId < b->buttonId;
            });

            if (!buttons.empty()) {
                int curIdx = player->focusedButtonIndex;
                if (keycode == 40) { // DOWN
                    curIdx = (curIdx + 1) % (int)buttons.size();
                } else if (keycode == 38) { // UP
                    curIdx = (curIdx - 1 + (int)buttons.size()) % (int)buttons.size();
                }

                if (curIdx != player->focusedButtonIndex) {
                    player->focusedButtonIndex = curIdx;
                    for (size_t i = 0; i < buttons.size(); i++) {
                        buttons[i]->isSelected = ((int)i == curIdx);
                        buttons[i]->currentLabel = buttons[i]->isSelected ? "Active_Selected" : "Active_Unselected";
                    }
                    if (g_as3ExternalCallback) {
                        uint8_t callBuf[sizeof(IggyExternalFunctionCallUTF16) + sizeof(IggyDataValue) * 2];
                        memset(callBuf, 0, sizeof(callBuf));
                        IggyExternalFunctionCallUTF16* call = (IggyExternalFunctionCallUTF16*)callBuf;
                        const wchar_t fnName[] = L"handleFocusChange";
                        call->function_name.string = (IggyUTF16*)fnName;
                        call->function_name.length = (S32)wcslen(fnName);
                        call->num_arguments = 2;
                        call->arguments[0].type = IGGY_DATATYPE_number;
                        call->arguments[0].number = (double)buttons[curIdx]->buttonId;
                        call->arguments[1].type = IGGY_DATATYPE_number;
                        call->arguments[1].number = 0.0;
                        g_as3ExternalCallback(g_as3UserData, player, call);
                    }
                }

                if (keycode == 13 || keycode == 32) { // ENTER / A button
                    if (curIdx >= 0 && curIdx < (int)buttons.size() && g_as3ExternalCallback) {
                        uint8_t callBuf[sizeof(IggyExternalFunctionCallUTF16) + sizeof(IggyDataValue) * 2];
                        memset(callBuf, 0, sizeof(callBuf));
                        IggyExternalFunctionCallUTF16* call = (IggyExternalFunctionCallUTF16*)callBuf;
                        const wchar_t fnName[] = L"handlePress";
                        call->function_name.string = (IggyUTF16*)fnName;
                        call->function_name.length = (S32)wcslen(fnName);
                        call->num_arguments = 2;
                        call->arguments[0].type = IGGY_DATATYPE_number;
                        call->arguments[0].number = (double)buttons[curIdx]->buttonId;
                        call->arguments[1].type = IGGY_DATATYPE_number;
                        call->arguments[1].number = 0.0;
                        __android_log_print(ANDROID_LOG_INFO, LOG_TAG, "[IGGY KEY PRESS] Button %s (buttonId=%d)",
                                            buttons[curIdx]->name.c_str(), buttons[curIdx]->buttonId);
                        g_as3ExternalCallback(g_as3UserData, player, call);
                    }
                }
            }
        }
    }
    return 1;
}
RADEXPFUNC rrbool RADEXPLINK IggyDebugGetMemoryUseInfo(Iggy *player, IggyLibrary lib, char const *category_string, S32 category_stringlen, S32 iteration, IggyMemoryUseInfo *data) { return 0; }

#endif // SCALEFORM_PROVIDES_IGGY_DRAW

bool CRIggyVRBridge::SaveUIScreenshot(const char* filename) {
    if (m_fboId == 0) return false;
    mkdir("/sdcard/Android/data/com.minecraft.legacy.vr/files", 0777);
    mkdir("/sdcard/Android/data/com.minecraft.legacy.vr/files/screenshots", 0777);

    FILE* f = fopen(filename, "wb");
    if (!f) {
        __android_log_print(ANDROID_LOG_ERROR, "MCLegacy", "Failed to open screenshot file: %s", filename);
        return false;
    }

    auto writeChunk = [&](const char* type, const uint8_t* data, size_t len) {
        uint32_t lenBE = ToBE32((uint32_t)len);
        fwrite(&lenBE, 1, 4, f);
        fwrite(type, 1, 4, f);
        if (len > 0 && data) {
            fwrite(data, 1, len, f);
        }
        uint32_t crc = crc32(0, Z_NULL, 0);
        crc = crc32(crc, (const Bytef*)type, 4);
        if (len > 0 && data) {
            crc = crc32(crc, (const Bytef*)data, (uInt)len);
        }
        uint32_t crcBE = ToBE32(crc);
        fwrite(&crcBE, 1, 4, f);
    };

    const uint8_t pngSig[8] = { 0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A };
    fwrite(pngSig, 1, 8, f);

    uint8_t ihdr[13];
    *(uint32_t*)(ihdr + 0) = ToBE32((uint32_t)m_uiWidth);
    *(uint32_t*)(ihdr + 4) = ToBE32((uint32_t)m_uiHeight);
    ihdr[8] = 8;  // bit depth
    ihdr[9] = 6;  // RGBA
    ihdr[10] = 0; // compression
    ihdr[11] = 0; // filter
    ihdr[12] = 0; // interlace
    writeChunk("IHDR", ihdr, 13);

    // Read directly from GPU FBO
    std::vector<uint32_t> gpuPixels(m_uiWidth * m_uiHeight);
    GLint prevFBO = 0;
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &prevFBO);
    glBindFramebuffer(GL_FRAMEBUFFER, m_fboId);
    glReadPixels(0, 0, m_uiWidth, m_uiHeight, GL_RGBA, GL_UNSIGNED_BYTE, gpuPixels.data());
    glBindFramebuffer(GL_FRAMEBUFFER, prevFBO);

    size_t scanlineLen = 1 + m_uiWidth * 4;
    std::vector<uint8_t> uncompressed(scanlineLen * m_uiHeight);
    for (int y = 0; y < m_uiHeight; ++y) {
        size_t rowStart = y * scanlineLen;
        uncompressed[rowStart] = 0; // filter None
        int srcY = m_uiHeight - 1 - y; // OpenGL FBO origin is bottom-left
        for (int x = 0; x < m_uiWidth; ++x) {
            uint32_t pix = gpuPixels[srcY * m_uiWidth + x];
            uncompressed[rowStart + 1 + x * 4 + 0] = (uint8_t)(pix & 0xFF);         // R
            uncompressed[rowStart + 1 + x * 4 + 1] = (uint8_t)((pix >> 8) & 0xFF);  // G
            uncompressed[rowStart + 1 + x * 4 + 2] = (uint8_t)((pix >> 16) & 0xFF); // B
            uncompressed[rowStart + 1 + x * 4 + 3] = (uint8_t)((pix >> 24) & 0xFF); // A
        }
    }

    uLongf destLen = compressBound((uLong)uncompressed.size());
    std::vector<uint8_t> compressed(destLen);
    if (compress(compressed.data(), &destLen, uncompressed.data(), (uLong)uncompressed.size()) == Z_OK) {
        writeChunk("IDAT", compressed.data(), (size_t)destLen);
    }
    writeChunk("IEND", nullptr, 0);

    fclose(f);
    __android_log_print(ANDROID_LOG_INFO, "MCLegacy", "[SCREENSHOT OK] UI texture saved: %s (%dx%d)", filename, m_uiWidth, m_uiHeight);
    return true;
}
