// ge.cpp - the PSP's geometry engine.
//
// The engine reads a display list of command words and turns them into
// pixels in the video RAM. This file implements the part of the engine
// the game needs: the state commands, the control flow, the vertex
// formats and a rasteriser for the primitive types.
//
// The decoding follows the hardware the game was written against. The
// reference is PPSSPP's GPU directory.

#include "psp/ge.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace gameport {
namespace psp {

namespace {

// The command numbers the engine understands.
enum GeCommand : u32 {
    kGeNop = 0x00,
    kGeVaddr = 0x01,
    kGeIaddr = 0x02,
    kGePrim = 0x04,
    kGeBezier = 0x05,
    kGeSpline = 0x06,
    kGeBoundingBox = 0x07,
    kGeJump = 0x08,
    kGeBJump = 0x09,
    kGeCall = 0x0A,
    kGeRet = 0x0B,
    kGeEnd = 0x0C,
    kGeSignal = 0x0E,
    kGeFinish = 0x0F,
    kGeBase = 0x10,
    kGeVertexType = 0x12,
    kGeOffsetAddr = 0x13,
    kGeOrigin = 0x14,
    kGeRegion1 = 0x15,
    kGeRegion2 = 0x16,
    kGeLightingEnable = 0x17,
    kGeLightEnable0 = 0x18,
    kGeLightEnable3 = 0x1B,
    kGeDepthClipEnable = 0x1C,
    kGeCullFaceEnable = 0x1D,
    kGeTextureMapEnable = 0x1E,
    kGeFogEnable = 0x1F,
    kGeDitherEnable = 0x20,
    kGeAlphaBlendEnable = 0x21,
    kGeAlphaTestEnable = 0x22,
    kGeZTestEnable = 0x23,
    kGeStencilTestEnable = 0x24,
    kGeAntiAliasEnable = 0x25,
    kGePatchCullEnable = 0x26,
    kGeColorTestEnable = 0x27,
    kGeLogicOpEnable = 0x28,
    kGeBoneMatrixNumber = 0x2A,
    kGeBoneMatrixData = 0x2B,
    kGeMorphWeight0 = 0x2C,
    kGeMorphWeight7 = 0x33,
    kGePatchDivision = 0x36,
    kGePatchPrimitive = 0x37,
    kGePatchFacing = 0x38,
    kGeWorldMatrixNumber = 0x3A,
    kGeWorldMatrixData = 0x3B,
    kGeViewMatrixNumber = 0x3C,
    kGeViewMatrixData = 0x3D,
    kGeProjMatrixNumber = 0x3E,
    kGeProjMatrixData = 0x3F,
    kGeTgenMatrixNumber = 0x40,
    kGeTgenMatrixData = 0x41,
    kGeViewportXScale = 0x42,
    kGeViewportYScale = 0x43,
    kGeViewportZScale = 0x44,
    kGeViewportXCenter = 0x45,
    kGeViewportYCenter = 0x46,
    kGeViewportZCenter = 0x47,
    kGeTexScaleU = 0x48,
    kGeTexScaleV = 0x49,
    kGeTexOffsetU = 0x4A,
    kGeTexOffsetV = 0x4B,
    kGeOffsetX = 0x4C,
    kGeOffsetY = 0x4D,
    kGeShadeMode = 0x50,
    kGeReverseNormal = 0x51,
    kGeMaterialUpdate = 0x53,
    kGeMaterialEmissive = 0x54,
    kGeMaterialAmbient = 0x55,
    kGeMaterialDiffuse = 0x56,
    kGeMaterialSpecular = 0x57,
    kGeMaterialAlpha = 0x58,
    kGeMaterialSpecularCoef = 0x5B,
    kGeAmbientColor = 0x5C,
    kGeAmbientAlpha = 0x5D,
    kGeLightMode = 0x5E,
    kGeLightType0 = 0x5F,
    kGeLightType3 = 0x62,
    kGeLightPosition0 = 0x63,
    kGeLightPosition3 = 0x6F,
    kGeLightDirection0 = 0x70,
    kGeLightDirection3 = 0x7C,
    kGeLightAttenuation0 = 0x7B,
    kGeLightAttenuation3 = 0x86,
    kGeLightCone0 = 0x87,
    kGeLightCone3 = 0x8A,
    kGeLightColor0 = 0x8F,
    kGeLightColor3 = 0x9A,
    kGeCull = 0x9B,
    kGeFrameBufferPointer = 0x9C,
    kGeFrameBufferWidth = 0x9D,
    kGeZBufferPointer = 0x9E,
    kGeZBufferWidth = 0x9F,
    kGeTextureAddress0 = 0xA0,
    kGeTextureAddress7 = 0xA7,
    kGeTextureBufferWidth0 = 0xA8,
    kGeTextureBufferWidth7 = 0xAF,
    kGeClutAddress = 0xB0,
    kGeClutAddressUpper = 0xB1,
    kGeTransferSource = 0xB2,
    kGeTransferSourceWidth = 0xB3,
    kGeTransferDestination = 0xB4,
    kGeTransferDestinationWidth = 0xB5,
    kGeTextureSize0 = 0xB8,
    kGeTextureSize7 = 0xBF,
    kGeTextureMapMode = 0xC0,
    kGeTextureShade = 0xC1,
    kGeTextureMode = 0xC2,
    kGeTextureFormat = 0xC3,
    kGeLoadClut = 0xC4,
    kGeClutFormat = 0xC5,
    kGeTextureFilter = 0xC6,
    kGeTextureWrap = 0xC7,
    kGeTextureLevel = 0xC8,
    kGeTextureFunction = 0xC9,
    kGeTextureEnvironmentColor = 0xCA,
    kGeTextureFlush = 0xCB,
    kGeTextureSync = 0xCC,
    kGeFog1 = 0xCD,
    kGeFog2 = 0xCE,
    kGeFogColor = 0xCF,
    kGeTextureLodSlope = 0xD0,
    kGeUnknownD1 = 0xD1,
    kGeFrameBufferPixelFormat = 0xD2,
    kGeClearMode = 0xD3,
    kGeScissor1 = 0xD4,
    kGeScissor2 = 0xD5,
    kGeMinZ = 0xD6,
    kGeMaxZ = 0xD7,
    kGeColorTest = 0xD8,
    kGeColorRef = 0xD9,
    kGeColorTestMask = 0xDA,
    kGeAlphaTest = 0xDB,
    kGeStencilTest = 0xDC,
    kGeStencilOp = 0xDD,
    kGeZTest = 0xDE,
    kGeBlendMode = 0xDF,
    kGeBlendFixedA = 0xE0,
    kGeBlendFixedB = 0xE1,
    kGeDither0 = 0xE2,
    kGeDither1 = 0xE3,
    kGeDither2 = 0xE4,
    kGeDither3 = 0xE5,
    kGeLogicOp = 0xE6,
    kGeZWriteDisable = 0xE7,
    kGeMaskRgb = 0xE8,
    kGeMaskAlpha = 0xE9,
    kGeTransferStart = 0xEA,
    kGeTransferSourcePosition = 0xEB,
    kGeTransferDestinationPosition = 0xEC,
    kGeTransferSize = 0xEE,
    kGeUnknownED = 0xED,
    kGeUnknownEF = 0xEF,
    // A second kind of no-op. The games fill their lists with it, most
    // often to make the engine wait a moment.
    kGeNopFF = 0xFF,
};

// The primitive types the engine can draw.
enum GePrimitive : u32 {
    kGePrimPoints = 0,
    kGePrimLines = 1,
    kGePrimLineStrip = 2,
    kGePrimTriangles = 3,
    kGePrimTriangleStrip = 4,
    kGePrimTriangleFan = 5,
    kGePrimRectangles = 6,
    kGePrimKeepPrevious = 7,
};

// The comparison functions the engine uses.
enum GeComparison : u32 {
    kGeNever = 0,
    kGeAlways = 1,
    kGeEqual = 2,
    kGeNotEqual = 3,
    kGeLess = 4,
    kGeLessEqual = 5,
    kGeGreater = 6,
    kGeGreaterEqual = 7,
};

// The vertex type's fields.
enum GeVertexType : u32 {
    kGeVTypeTransform = 0u << 23,
    kGeVTypeThrough = 1u << 23,
    kGeVTypeTcNone = 0u,
    kGeVTypeTc8Bit = 1u,
    kGeVTypeTc16Bit = 2u,
    kGeVTypeTcFloat = 3u,
    kGeVTypeColNone = 0u,
    kGeVTypeCol565 = 4u,
    kGeVTypeCol5551 = 5u,
    kGeVTypeCol4444 = 6u,
    kGeVTypeCol8888 = 7u,
    kGeVTypeNrmNone = 0u,
    kGeVTypeNrm8Bit = 1u,
    kGeVTypeNrm16Bit = 2u,
    kGeVTypeNrmFloat = 3u,
    kGeVTypePos8Bit = 1u,
    kGeVTypePos16Bit = 2u,
    kGeVTypePosFloat = 3u,
    kGeVTypeWeightNone = 0u,
    kGeVTypeWeight8Bit = 1u,
    kGeVTypeWeight16Bit = 2u,
    kGeVTypeWeightFloat = 3u,
    kGeVTypeIndexNone = 0u,
    kGeVTypeIndex8Bit = 1u,
    kGeVTypeIndex16Bit = 2u,
    kGeVTypeIndex32Bit = 3u,
};

// The sizes of the vertex's parts, and the alignment they need.
const u8 kTcSize[4] = {0, 2, 4, 8};
const u8 kTcAlign[4] = {0, 1, 2, 4};
const u8 kColSize[8] = {0, 0, 0, 0, 2, 2, 2, 4};
const u8 kColAlign[8] = {0, 0, 0, 0, 2, 2, 2, 4};
const u8 kNrmSize[4] = {0, 3, 6, 12};
const u8 kNrmAlign[4] = {0, 1, 2, 4};
// The position is always there, even when the vertex type says there
// is none: the field still takes up its space.
const u8 kPosSize[4] = {3, 3, 6, 12};
const u8 kPosAlign[4] = {1, 1, 2, 4};
const u8 kWeightSize[4] = {0, 1, 2, 4};
const u8 kWeightAlign[4] = {0, 1, 2, 4};

inline u32 alignUp(u32 value, u32 alignment) {
    if (alignment <= 1) {
        return value;
    }
    return (value + alignment - 1) & ~(alignment - 1);
}

// The engine's twenty four bit floats: the low eight bits of the real
// float are not stored.
inline float float24(u32 data) {
    const u32 bits = data << 8;
    float value = 0.0f;
    std::memcpy(&value, &bits, sizeof(value));
    return value;
}

// Reads a little endian value out of the guest's memory.
inline u32 readLE32(const u8 *bytes) {
    return static_cast<u32>(bytes[0]) | (static_cast<u32>(bytes[1]) << 8) |
           (static_cast<u32>(bytes[2]) << 16) |
           (static_cast<u32>(bytes[3]) << 24);
}

inline u16 readLE16(const u8 *bytes) {
    return static_cast<u16>(bytes[0] | (bytes[1] << 8));
}

// The number of bits each texel of a texture takes.
inline u32 textureBitsPerPixel(u32 format) {
    switch (format) {
    case kGeFormat565:
    case kGeFormat5551:
    case kGeFormat4444:
        return 16;
    case kGeFormat8888:
        return 32;
    case kGeFormatClut4:
        return 4;
    case kGeFormatClut8:
        return 8;
    case kGeFormatClut16:
        return 16;
    case kGeFormatClut32:
        return 32;
    default:
        return 0;
    }
}

// The mask that keeps the buffer width of a texture aligned to the
// size of its texels.
inline u32 textureAlignMask(u32 format) {
    switch (format) {
    case kGeFormat565:
    case kGeFormat5551:
    case kGeFormat4444:
        return 0x7FF & ~7u;
    case kGeFormat8888:
        return 0x7FF & ~3u;
    case kGeFormatClut4:
        return 0x7FF & ~31u;
    case kGeFormatClut8:
        return 0x7FF & ~15u;
    case kGeFormatClut16:
        return 0x7FF & ~7u;
    case kGeFormatClut32:
        return 0x7FF & ~3u;
    default:
        return 0;
    }
}

// A colour with eight bits per channel.
struct Color {
    float r = 0.0f;
    float g = 0.0f;
    float b = 0.0f;
    float a = 0.0f;
};

// The number of the lists that were traced, and the number that ran, so
// that the trace only covers the first few lists and a frame from the
// middle of the run can be picked with GAMEPORT_GE_TRACE_AFTER.
int gTracedLists = 0;
int gListIndex = 0;

// Whether the commands should be printed as they run. The environment
// variable holds the number of lists to trace, and
// GAMEPORT_GE_TRACE_AFTER how many lists to let pass first.
bool traceEnabled() {
    static const int count = []() {
        const char *value = std::getenv("GAMEPORT_GE_TRACE");
        return value != nullptr ? std::atoi(value) : 0;
    }();
    static const int after = []() {
        const char *value = std::getenv("GAMEPORT_GE_TRACE_AFTER");
        return value != nullptr ? std::atoi(value) : 0;
    }();
    return count > 0 && gTracedLists < count && gListIndex > after;
}

size_t remainingRegionBytes(const Memory &memory, u32 address) {
    if (address == 0) {
        return 0;
    }
    const MemoryRegion *region = memory.regionAt(address);
    if (region == nullptr || address < region->base) {
        return 0;
    }
    const u32 offset = address - region->base;
    if (offset >= region->size) {
        return 0;
    }
    return static_cast<size_t>(region->size - offset);
}

// Decodes one PSP hardware pixel (BGR565, ABGR1555, ABGR4444, ABGR8888) to
// 8-bit RGBA channels.
void decodePixelRgba(const u8 *bytes, u32 format, u32 *r, u32 *g, u32 *b, u32 *a) {
    if (format == kGeFormat565) {
        const u16 value = readLE16(bytes);
        *r = (value & 0x1Fu) * 255u / 31u;
        *g = ((value >> 5) & 0x3Fu) * 255u / 63u;
        *b = ((value >> 11) & 0x1Fu) * 255u / 31u;
        *a = 255u;
    } else if (format == kGeFormat5551) {
        const u16 value = readLE16(bytes);
        *r = (value & 0x1Fu) * 255u / 31u;
        *g = ((value >> 5) & 0x1Fu) * 255u / 31u;
        *b = ((value >> 10) & 0x1Fu) * 255u / 31u;
        *a = (value & 0x8000u) != 0 ? 255u : 0u;
    } else if (format == kGeFormat4444) {
        const u16 value = readLE16(bytes);
        *r = (value & 0xFu) * 17u;
        *g = ((value >> 4) & 0xFu) * 17u;
        *b = ((value >> 8) & 0xFu) * 17u;
        *a = ((value >> 12) & 0xFu) * 17u;
    } else {
        const u32 value = readLE32(bytes);
        *r = value & 0xFFu;
        *g = (value >> 8) & 0xFFu;
        *b = (value >> 16) & 0xFFu;
        *a = (value >> 24) & 0xFFu;
    }
}

void packPixelRgba(u8 *pixel, u32 format, u32 r, u32 g, u32 b, u32 a) {
    if (format == kGeFormat565) {
        const u16 value = static_cast<u16>((r >> 3) | ((g >> 2) << 5) |
                                           ((b >> 3) << 11));
        pixel[0] = static_cast<u8>(value & 0xFFu);
        pixel[1] = static_cast<u8>(value >> 8);
    } else if (format == kGeFormat5551) {
        const u16 value = static_cast<u16>((r >> 3) | ((g >> 3) << 5) |
                                           ((b >> 3) << 10) |
                                           (a >= 128u ? 0x8000u : 0u));
        pixel[0] = static_cast<u8>(value & 0xFFu);
        pixel[1] = static_cast<u8>(value >> 8);
    } else if (format == kGeFormat4444) {
        const u16 value = static_cast<u16>((r >> 4) | ((g >> 4) << 4) |
                                           ((b >> 4) << 8) | ((a >> 4) << 12));
        pixel[0] = static_cast<u8>(value & 0xFFu);
        pixel[1] = static_cast<u8>(value >> 8);
    } else {
        const u32 value = r | (g << 8) | (b << 16) | (a << 24);
        pixel[0] = static_cast<u8>(value & 0xFFu);
        pixel[1] = static_cast<u8>((value >> 8) & 0xFFu);
        pixel[2] = static_cast<u8>((value >> 16) & 0xFFu);
        pixel[3] = static_cast<u8>((value >> 24) & 0xFFu);
    }
}

u32 countNonBlackPixelsInBuffer(const Memory &memory, u32 address, u32 stride,
                                u32 format, u32 width, u32 height) {
    if (address == 0 || stride == 0 || width == 0 || height == 0) {
        return 0;
    }
    const u8 *pixels = memory.hostPointer(address);
    const size_t available = remainingRegionBytes(memory, address);
    if (pixels == nullptr || available == 0) {
        return 0;
    }
    const u32 bytesPerPixel = format < 3 ? 2 : 4;
    const size_t rowSpan = static_cast<size_t>(width) * bytesPerPixel;
    u32 nonBlackPixels = 0;
    for (u32 y = 0; y < height; ++y) {
        const size_t rowOffset = static_cast<size_t>(y) * stride * bytesPerPixel;
        if (rowOffset + rowSpan > available) {
            break;
        }
        const u8 *row = pixels + rowOffset;
        for (u32 x = 0; x < width; ++x) {
            u32 r = 0, g = 0, b = 0, a = 255;
            decodePixelRgba(row + static_cast<size_t>(x) * bytesPerPixel, format,
                            &r, &g, &b, &a);
            if (r != 0 || g != 0 || b != 0) {
                ++nonBlackPixels;
            }
        }
    }
    return nonBlackPixels;
}

} // namespace

GeContext::GeContext(Memory &memory) : memory_(memory) {
    reset();
}

void GeContext::reset() {
    framebufferAddress_ = 0;
    framebufferWidth_ = 0;
    framebufferFormat_ = kGeFormat8888;
    zbufferAddress_ = 0;
    zbufferWidth_ = 0;

    viewportXScale_ = 0.0f;
    viewportYScale_ = 0.0f;
    viewportZScale_ = 0.0f;
    viewportXCenter_ = 0.0f;
    viewportYCenter_ = 0.0f;
    viewportZCenter_ = 0.0f;
    offsetX_ = 0.0f;
    offsetY_ = 0.0f;

    scissorX1_ = 0;
    scissorY1_ = 0;
    scissorX2_ = 0x3FF;
    scissorY2_ = 0x3FF;

    base_ = 0;
    offsetAddress_ = 0;
    originAddress_ = 0;

    vertexType_ = 0;
    vertexAddress_ = 0;
    indexAddress_ = 0;

    clearMode_ = 0;
    alphaTest_ = 0;
    zTest_ = 0;
    blendMode_ = 0;
    blendFixedA_ = 0;
    blendFixedB_ = 0;
    shadeMode_ = 1;
    cull_ = 0;

    alphaBlendEnabled_ = false;
    alphaTestEnabled_ = false;
    zTestEnabled_ = false;
    cullFaceEnabled_ = false;
    depthClipEnabled_ = false;
    textureEnabled_ = false;
    ditherEnabled_ = false;

    std::memset(worldMatrix_, 0, sizeof(worldMatrix_));
    std::memset(viewMatrix_, 0, sizeof(viewMatrix_));
    std::memset(projectionMatrix_, 0, sizeof(projectionMatrix_));
    std::memset(textureMatrix_, 0, sizeof(textureMatrix_));

    for (Texture &texture : textures_) {
        texture = Texture();
    }
    clutAddress_ = 0;
    clutAddressUpper_ = 0;
    clutFormat_ = 3;

    commandCount_ = 0;
    drawCount_ = 0;
    unknownCount_ = 0;
    ignoredCount_ = 0;
    pixelCount_ = 0;
    culledCount_ = 0;
    brightPixelCount_ = 0;
    normalDrawnSinceLastClear_ = false;
    lastNonBlackPixels_ = 0;
    lastTotalPixels_ = 0;
    lastDisplayNonBlackPixels_ = 0;
    lastRenderNonBlackPixels_ = 0;
    lastReadSource_ = 0;
    lastReadHadAddress_ = false;
    lastReadHadStride_ = false;

    lists_.clear();
    currentList_ = -1;
}

void GeContext::setDisplayFramebuffer(u32 address, u32 stride, u32 format) {
    displayFramebuffer_ = address;
    displayStride_ = stride;
    displayFormat_ = format;
    // Frame boundary: allow the next frame's clear strips to run again.
    normalDrawnSinceLastClear_ = false;
    ++displaySetFrameBufCalls_;
}

void GeContext::setDisplaySize(u32 width, u32 height) {
    displayWidth_ = width;
    displayHeight_ = height;
    ++displaySetModeCalls_;
}

void GeContext::readDisplayFramebuffer(std::vector<u8> *out) const {
    lastNonBlackPixels_ = 0;
    lastTotalPixels_ = 0;
    lastDisplayNonBlackPixels_ = 0;
    lastRenderNonBlackPixels_ = 0;
    lastReadSource_ = 0;
    lastReadHadAddress_ = false;
    lastReadHadStride_ = false;
    if (out == nullptr) {
        return;
    }
    out->clear();
    const u32 width = displayWidth_;
    const u32 height = displayHeight_;
    if (width == 0 || height == 0) {
        return;
    }

    // Prefer the scanout buffer set via sceDisplaySetFrameBuf to match real
    // PSP presentation, falling back to the GE render target before the game
    // calls sceDisplaySetFrameBuf.
    u32 address = displayFramebuffer_;
    u32 stride = displayStride_;
    u32 format = displayFormat_;
    u32 source = 1;
    if (address == 0 || stride == 0) {
        address = framebufferAddress_;
        stride = framebufferWidth_;
        format = framebufferFormat_;
        source = 2;
    }
    if (address == 0 || stride == 0) {
        return;
    }

    const u8 *pixels = memory_.hostPointer(address);
    const size_t available = remainingRegionBytes(memory_, address);
    if (pixels == nullptr || available == 0) {
        return;
    }

    out->assign(static_cast<size_t>(width) * height * 4, 0);
    lastReadHadAddress_ = true;
    lastReadHadStride_ = true;
    lastReadSource_ = source;
    lastTotalPixels_ = width * height;

    const u32 bytesPerPixel = format < 3 ? 2 : 4;
    const size_t rowSpan = static_cast<size_t>(width) * bytesPerPixel;
    u32 nonBlackPixels = 0;
    for (u32 y = 0; y < height; ++y) {
        const size_t rowOffset = static_cast<size_t>(y) * stride * bytesPerPixel;
        if (rowOffset + rowSpan > available) {
            break;
        }
        const u8 *row = pixels + rowOffset;
        u8 *destination = out->data() + static_cast<size_t>(y) * width * 4;
        for (u32 x = 0; x < width; ++x) {
            u32 r = 0;
            u32 g = 0;
            u32 b = 0;
            u32 a = 255;
            decodePixelRgba(row + static_cast<size_t>(x) * bytesPerPixel, format,
                            &r, &g, &b, &a);
            destination[x * 4 + 0] = static_cast<u8>(r);
            destination[x * 4 + 1] = static_cast<u8>(g);
            destination[x * 4 + 2] = static_cast<u8>(b);
            destination[x * 4 + 3] = static_cast<u8>(a);
            if (r != 0 || g != 0 || b != 0) {
                ++nonBlackPixels;
            }
        }
    }
    lastNonBlackPixels_ = nonBlackPixels;

    const bool sameBuffer = (displayFramebuffer_ == framebufferAddress_ &&
                             displayStride_ == framebufferWidth_ &&
                             displayFormat_ == framebufferFormat_);
    if (source == 1) {
        lastDisplayNonBlackPixels_ = nonBlackPixels;
        lastRenderNonBlackPixels_ =
            sameBuffer ? nonBlackPixels
                       : countNonBlackPixelsInBuffer(memory_, framebufferAddress_,
                                                     framebufferWidth_,
                                                     framebufferFormat_, width,
                                                     height);
    } else {
        lastRenderNonBlackPixels_ = nonBlackPixels;
        lastDisplayNonBlackPixels_ =
            sameBuffer ? nonBlackPixels
                       : countNonBlackPixelsInBuffer(memory_, displayFramebuffer_,
                                                     displayStride_, displayFormat_,
                                                     width, height);
    }
}

// The part of the engine that reads the list and draws into the VRAM.
//
// The class is private to this file: the geometry engine's state lives
// in GeContext, and this helper only holds what is needed while one
// list runs.
class GeListRunner {
  public:
    GeListRunner(GeContext &owner, Memory &memory) : owner_(owner), memory_(memory) {}

    void run(u32 startPc, u32 stopPc, std::vector<u32> *stack, bool *stalled);

    // Where the engine got to in the list.
    u32 lastPc() const { return pc_; }

    // Whether the list ran to its end rather than stopping at the
    // stall address.
    bool ended() const { return ended_; }

  private:
    struct Vertex {
        float x = 0.0f;
        float y = 0.0f;
        float z = 0.0f;
        float u = 0.0f;
        float v = 0.0f;
        float r = 1.0f;
        float g = 1.0f;
        float b = 1.0f;
        float a = 1.0f;
        float inverseW = 1.0f;
        // Normalised device coordinates before the viewport transform,
        // kept so that triangles can be clipped against the view frustum.
        float ndcX = 0.0f;
        float ndcY = 0.0f;
        float ndcZ = 0.0f;
    };

    // The offsets of the parts inside one vertex.
    struct Layout {
        u32 size = 0;
        u32 oneSize = 0;
        u32 weightOffset = 0;
        u32 textureOffset = 0;
        u32 colorOffset = 0;
        u32 normalOffset = 0;
        u32 positionOffset = 0;
        u32 textureType = 0;
        u32 colorType = 0;
        u32 normalType = 0;
        u32 positionType = 0;
        u32 weightType = 0;
        u32 weightCount = 1;
        u32 morphCount = 1;
        bool through = false;
    };

    u32 relativeAddress(u32 data) const {
        const u32 baseExtended = ((owner_.base_ & 0x000F0000u) << 8) | data;
        return (owner_.offsetAddress_ + baseExtended) & 0x0FFFFFFFu;
    }

    Layout vertexLayout() const;
    void readVertex(u32 address, const Layout &layout, Vertex *vertex) const;
    void transform(Vertex *vertex) const;
    void draw(u32 primitive, u32 count);
    void drawTriangle(const Vertex &a, const Vertex &b, const Vertex &c);
    void clipAndDrawTriangle(const Vertex &a, const Vertex &b, const Vertex &c);
    void drawLine(const Vertex &a, const Vertex &b);
    void drawPoint(const Vertex &a);
    void drawRectangle(const Vertex &a, const Vertex &b);
    void clipToScissor(int *left, int *top, int *right, int *bottom) const;
    void writePixel(int x, int y, const Color &color, float depth);
    Color shade(const Vertex &vertex, float u, float v) const;
    Color sampleTexture(float u, float v) const;
    Color paletteColor(u32 index) const;

    GeContext &owner_;
    Memory &memory_;
    // Whether the commands are printed as they run. The trace is only
    // turned on for debugging, and it only covers the first lists.
    bool trace_ = false;
    // Where the list is running.
    u32 pc_ = 0;
    // Whether the list ran to its end.
    bool ended_ = false;
    u32 vertexAddress_ = 0;
    u32 indexAddress_ = 0;
    u32 primitive_ = kGePrimTriangles;
    // The primitive type of the draw that is running. The engine only
    // throws away the back faces of triangles, so the type decides
    // whether the faces are thrown away at all.
    u32 drawPrimitive_ = kGePrimTriangles;
    u32 vertexType_ = 0;
    Layout layout_;
    // The framebuffer the list draws into.
    u8 *pixels_ = nullptr;
    size_t fbRemainingBytes_ = 0;
    u32 stride_ = 0;
    u32 format_ = kGeFormat8888;
    u32 bytesPerPixel_ = 4;
    u16 *depth_ = nullptr;
    size_t depthRemainingBytes_ = 0;
    u32 depthStride_ = 0;
    // The list's own state for the CALL and RET commands.
    std::vector<u32> *stack_ = nullptr;
};

// The offsets of the parts inside one vertex.
//
// The parts follow each other in a fixed order and each one starts at
// its own alignment. The whole vertex is then rounded up so that the
// next one starts at a multiple of the largest alignment.
GeListRunner::Layout GeListRunner::vertexLayout() const {
    Layout layout;
    layout.through = (vertexType_ & kGeVTypeThrough) != 0;
    layout.textureType = vertexType_ & 3;
    layout.colorType = (vertexType_ >> 2) & 7;
    layout.normalType = (vertexType_ >> 5) & 3;
    layout.positionType = (vertexType_ >> 7) & 3;
    layout.weightType = (vertexType_ >> 9) & 3;
    layout.weightCount = ((vertexType_ >> 14) & 7) + 1;
    layout.morphCount = ((vertexType_ >> 18) & 7) + 1;

    u32 size = 0;
    u32 biggest = 0;
    if (layout.weightType != kGeVTypeWeightNone) {
        layout.weightOffset = size;
        size += kWeightSize[layout.weightType & 3] * layout.weightCount;
        biggest = std::max<u32>(biggest, kWeightAlign[layout.weightType & 3]);
    }
    if (layout.textureType != kGeVTypeTcNone) {
        size = alignUp(size, kTcAlign[layout.textureType & 3]);
        layout.textureOffset = size;
        size += kTcSize[layout.textureType & 3];
        biggest = std::max<u32>(biggest, kTcAlign[layout.textureType & 3]);
    }
    if (layout.colorType != kGeVTypeColNone) {
        size = alignUp(size, kColAlign[layout.colorType & 7]);
        layout.colorOffset = size;
        size += kColSize[layout.colorType & 7];
        biggest = std::max<u32>(biggest, kColAlign[layout.colorType & 7]);
    }
    if (layout.normalType != kGeVTypeNrmNone) {
        size = alignUp(size, kNrmAlign[layout.normalType & 3]);
        layout.normalOffset = size;
        size += kNrmSize[layout.normalType & 3];
        biggest = std::max<u32>(biggest, kNrmAlign[layout.normalType & 3]);
    }
    size = alignUp(size, kPosAlign[layout.positionType & 3]);
    layout.positionOffset = size;
    size += kPosSize[layout.positionType & 3];
    biggest = std::max<u32>(biggest, kPosAlign[layout.positionType & 3]);

    size = alignUp(size, biggest);
    layout.oneSize = size;
    layout.size = size * layout.morphCount;
    return layout;
}

void GeListRunner::readVertex(u32 address, const Layout &layout, Vertex *vertex) const {
    const u8 *bytes = memory_.hostPointer(address);
    if (bytes == nullptr) {
        return;
    }

    vertex->u = 0.0f;
    vertex->v = 0.0f;
    vertex->r = 1.0f;
    vertex->g = 1.0f;
    vertex->b = 1.0f;
    vertex->a = 1.0f;

    switch (layout.textureType & 3) {
    case kGeVTypeTc8Bit: {
        const u8 *source = bytes + layout.textureOffset;
        // The texture coordinates are unsigned fixed point: the engine
        // writes 0x80 for one texture length in an eight bit coordinate
        // and 0x8000 in a sixteen bit one, so the value is scaled by
        // that, not by the largest value the field can hold.
        vertex->u = source[0] * (1.0f / 128.0f);
        vertex->v = source[1] * (1.0f / 128.0f);
        break;
    }
    case kGeVTypeTc16Bit: {
        const u8 *source = bytes + layout.textureOffset;
        vertex->u = readLE16(source) * (1.0f / 32768.0f);
        vertex->v = readLE16(source + 2) * (1.0f / 32768.0f);
        break;
    }
    case kGeVTypeTcFloat: {
        const u8 *source = bytes + layout.textureOffset;
        float u = 0.0f;
        float v = 0.0f;
        std::memcpy(&u, source, 4);
        std::memcpy(&v, source + 4, 4);
        vertex->u = u;
        vertex->v = v;
        break;
    }
    default:
        break;
    }

    switch (layout.colorType & 7) {
    case kGeVTypeCol565: {
        const u16 value = readLE16(bytes + layout.colorOffset);
        vertex->r = ((value >> 11) & 0x1F) * (1.0f / 31.0f);
        vertex->g = ((value >> 5) & 0x3F) * (1.0f / 63.0f);
        vertex->b = (value & 0x1F) * (1.0f / 31.0f);
        vertex->a = 1.0f;
        break;
    }
    case kGeVTypeCol5551: {
        const u16 value = readLE16(bytes + layout.colorOffset);
        vertex->r = ((value >> 11) & 0x1F) * (1.0f / 31.0f);
        vertex->g = ((value >> 6) & 0x1F) * (1.0f / 31.0f);
        vertex->b = ((value >> 1) & 0x1F) * (1.0f / 31.0f);
        vertex->a = (value & 1) != 0 ? 1.0f : 0.0f;
        break;
    }
    case kGeVTypeCol4444: {
        const u16 value = readLE16(bytes + layout.colorOffset);
        vertex->r = ((value >> 12) & 0xF) * (1.0f / 15.0f);
        vertex->g = ((value >> 8) & 0xF) * (1.0f / 15.0f);
        vertex->b = ((value >> 4) & 0xF) * (1.0f / 15.0f);
        vertex->a = (value & 0xF) * (1.0f / 15.0f);
        break;
    }
    case kGeVTypeCol8888: {
        const u32 value = readLE32(bytes + layout.colorOffset);
        vertex->r = (value & 0xFF) * (1.0f / 255.0f);
        vertex->g = ((value >> 8) & 0xFF) * (1.0f / 255.0f);
        vertex->b = ((value >> 16) & 0xFF) * (1.0f / 255.0f);
        vertex->a = ((value >> 24) & 0xFF) * (1.0f / 255.0f);
        break;
    }
    default:
        break;
    }

    switch (layout.positionType & 3) {
    case kGeVTypePos8Bit: {
        const u8 *source = bytes + layout.positionOffset;
        vertex->x = static_cast<float>(static_cast<s8>(source[0])) * (1.0f / 128.0f);
        vertex->y = static_cast<float>(static_cast<s8>(source[1])) * (1.0f / 128.0f);
        vertex->z = static_cast<float>(source[2]) * (1.0f / 128.0f);
        break;
    }
    case kGeVTypePos16Bit: {
        const u8 *source = bytes + layout.positionOffset;
        const s16 x = static_cast<s16>(readLE16(source));
        const s16 y = static_cast<s16>(readLE16(source + 2));
        const u16 z = readLE16(source + 4);
        if (layout.through) {
            // In through mode the position is already on the screen.
            vertex->x = static_cast<float>(x);
            vertex->y = static_cast<float>(y);
            vertex->z = static_cast<float>(z);
        } else {
            vertex->x = static_cast<float>(x) * (1.0f / 32768.0f);
            vertex->y = static_cast<float>(y) * (1.0f / 32768.0f);
            vertex->z = static_cast<float>(z) * (1.0f / 32768.0f);
        }
        break;
    }
    case kGeVTypePosFloat: {
        const u8 *source = bytes + layout.positionOffset;
        float x = 0.0f;
        float y = 0.0f;
        float z = 0.0f;
        std::memcpy(&x, source, 4);
        std::memcpy(&y, source + 4, 4);
        std::memcpy(&z, source + 8, 4);
        if (layout.through) {
            vertex->x = x;
            vertex->y = y;
            vertex->z = z >= 65535.0f ? 65535.0f : (z > 0.0f ? z : 0.0f);
        } else {
            vertex->x = x;
            vertex->y = y;
            vertex->z = z;
        }
        break;
    }
    default:
        break;
    }
}

void GeListRunner::transform(Vertex *vertex) const {
    if (layout_.through) {
        vertex->inverseW = 1.0f;
        return;
    }

    // The world, the view and the projection matrix, in that order.
    //
    // The hardware reads the world and the view matrix as four columns of
    // three numbers: the first three columns are the three rows of the
    // rotation and the fourth column is the translation. The fourth row
    // of the matrix is not stored at all; it is always (0, 0, 0, 1).
    //
    // The projection matrix is stored the same way, but with four numbers
    // in each column, so that it can hold the perspective term in its
    // fourth row. This engine leaves that row at zero, which makes the
    // projection an affine one: the coordinates that come out of it are
    // already the normalised ones and no perspective divide happens. The
    // divide below falls back to one for that case.
    float position[4] = {vertex->x, vertex->y, vertex->z, 1.0f};
    for (int pass = 0; pass < 2; ++pass) {
        const float *matrix = pass == 0 ? owner_.worldMatrix_ : owner_.viewMatrix_;
        float result[4] = {0.0f, 0.0f, 0.0f, position[3]};
        for (u32 column = 0; column < 4; ++column) {
            for (u32 row = 0; row < 3; ++row) {
                // The matrix is stored in columns of three numbers.
                result[row] += matrix[column * 3 + row] * position[column];
            }
        }
        std::memcpy(position, result, sizeof(position));
    }
    {
        const float *matrix = owner_.projectionMatrix_;
        float result[4] = {0.0f, 0.0f, 0.0f, 0.0f};
        for (u32 column = 0; column < 4; ++column) {
            for (u32 row = 0; row < 4; ++row) {
                result[row] += matrix[column * 4 + row] * position[column];
            }
        }
        std::memcpy(position, result, sizeof(position));
    }

    float w = position[3];
    if (w == 0.0f) {
        // The projection matrix has no perspective row, so the engine's
        // coordinates are affine and the divide is by one.
        w = 1.0f;
    }
    vertex->inverseW = 1.0f / w;
    const float ndcX = position[0] * vertex->inverseW;
    const float ndcY = position[1] * vertex->inverseW;
    const float ndcZ = position[2] * vertex->inverseW;
    vertex->ndcX = ndcX;
    vertex->ndcY = ndcY;
    vertex->ndcZ = ndcZ;

    vertex->x = owner_.viewportXScale_ * ndcX + owner_.viewportXCenter_ - owner_.offsetX_;
    vertex->y = owner_.viewportYScale_ * ndcY + owner_.viewportYCenter_ - owner_.offsetY_;
    vertex->z = owner_.viewportZScale_ * ndcZ + owner_.viewportZCenter_;
}

Color GeListRunner::sampleTexture(float u, float v) const {
    Color color;
    color.r = 1.0f;
    color.g = 1.0f;
    color.b = 1.0f;
    color.a = 1.0f;

    const GeContext::Texture &texture = owner_.textures_[0];
    if (texture.address == 0) {
        return color;
    }
    const u32 format = texture.format;

    const u32 width = texture.width;
    const u32 height = texture.height;
    if (width == 0 || height == 0) {
        return color;
    }

    // The address of the texture is in the same address space as the
    // rest of the game. The low part comes from the texture address
    // command and the top four bits from the buffer width command, the
    // same way the hardware puts them together.
    const u32 textureAddress =
        (texture.address & 0x00FFFFF0u) | ((texture.bufferWidth << 8) & 0x0F000000u);

    // The buffer width is the number of texels in a row of the texture's
    // memory. It is rounded down so that a row takes a multiple of
    // sixteen bytes.
    u32 bufferWidth = texture.bufferWidth & textureAlignMask(format);
    if (bufferWidth == 0) {
        // A texture that is narrower than sixteen bytes is padded out to
        // sixteen bytes.
        bufferWidth = (8 * 16) / textureBitsPerPixel(format);
    }
    const u32 rowBytes = bufferWidth * textureBitsPerPixel(format) / 8;

    const bool repeatU = (owner_.textures_[0].wrap & 1) == 0;
    const bool repeatV = ((owner_.textures_[0].wrap >> 8) & 1) == 0;
    auto wrap = [](float value, bool repeat) -> float {
        if (repeat) {
            value = std::fmod(value, 1.0f);
            if (value < 0.0f) {
                value += 1.0f;
            }
            return value;
        }
        return std::min(std::max(value, 0.0f), 1.0f);
    };
    auto wrapCoord = [](int coord, u32 limit, bool repeat) -> u32 {
        if (repeat) {
            int wrapped = coord % static_cast<int>(limit);
            if (wrapped < 0) {
                wrapped += static_cast<int>(limit);
            }
            return static_cast<u32>(wrapped);
        }
        if (coord < 0) {
            return 0;
        }
        if (static_cast<u32>(coord) >= limit) {
            return limit - 1;
        }
        return static_cast<u32>(coord);
    };

    const float texelU = wrap(u, repeatU) * static_cast<float>(width);
    const float texelV = wrap(v, repeatV) * static_cast<float>(height);

    const bool linear = (texture.filter & 1) != 0;
    const float floorU = std::floor(texelU);
    const float floorV = std::floor(texelV);
    const int rawX0 = static_cast<int>(floorU);
    const int rawY0 = static_cast<int>(floorV);
    const u32 x0 = wrapCoord(rawX0, width, repeatU);
    const u32 y0 = wrapCoord(rawY0, height, repeatV);
    const u32 x1 = wrapCoord(rawX0 + 1, width, repeatU);
    const u32 y1 = wrapCoord(rawY0 + 1, height, repeatV);
    const float fractionU = texelU - floorU;
    const float fractionV = texelV - floorV;

    auto texel = [&](u32 x, u32 y) -> Color {
        Color result;
        result.r = 0.0f;
        result.g = 0.0f;
        result.b = 0.0f;
        result.a = 1.0f;
        if (x >= width || y >= height) {
            return result;
        }
        if (format == kGeFormatClut4) {
            // Two texels share a byte: low nibble for even x, high for odd x.
            const u8 *packed =
                memory_.hostPointer(textureAddress + y * rowBytes + x / 2);
            if (packed == nullptr) {
                return result;
            }
            const u32 index = (packed[0] >> ((x & 1) * 4)) & 0xFu;
            return paletteColor(index);
        }
        u32 address = textureAddress + y * rowBytes;
        if (format == kGeFormat565 || format == kGeFormat5551 ||
            format == kGeFormat4444 || format == kGeFormatClut16) {
            address += x * 2;
        } else if (format == kGeFormat8888 || format == kGeFormatClut32) {
            address += x * 4;
        } else if (format == kGeFormatClut8) {
            address += x;
        }
        const u8 *bytes = memory_.hostPointer(address);
        if (bytes == nullptr) {
            return result;
        }
        if (format <= kGeFormat8888) {
            u32 r = 0, g = 0, b = 0, a = 255;
            decodePixelRgba(bytes, format, &r, &g, &b, &a);
            result.r = r * (1.0f / 255.0f);
            result.g = g * (1.0f / 255.0f);
            result.b = b * (1.0f / 255.0f);
            result.a = a * (1.0f / 255.0f);
            return result;
        }
        u32 index = 0;
        if (format == kGeFormatClut8) {
            index = bytes[0];
        } else if (format == kGeFormatClut16) {
            index = readLE16(bytes);
        } else {
            index = readLE32(bytes);
        }
        return paletteColor(index);
    };

    const Color c00 = texel(x0, y0);
    if (!linear) {
        return c00;
    }
    const Color c10 = texel(x1, y0);
    const Color c01 = texel(x0, y1);
    const Color c11 = texel(x1, y1);
    auto mix = [&](float a, float b, float t) { return a + (b - a) * t; };
    Color result;
    result.r = mix(mix(c00.r, c10.r, fractionU), mix(c01.r, c11.r, fractionU),
                   fractionV);
    result.g = mix(mix(c00.g, c10.g, fractionU), mix(c01.g, c11.g, fractionU),
                   fractionV);
    result.b = mix(mix(c00.b, c10.b, fractionU), mix(c01.b, c11.b, fractionU),
                   fractionV);
    result.a = mix(mix(c00.a, c10.a, fractionU), mix(c01.a, c11.a, fractionU),
                   fractionV);
    return result;
}

Color GeListRunner::paletteColor(u32 index) const {
    // The colour lookup table holds the colours the palette formats
    // point at. Its address is built the same way the texture's is: the
    // low part from one command and the top four bits from the other.
    const u32 address =
        (owner_.clutAddress_ & 0x00FFFFF0u) |
        ((owner_.clutAddressUpper_ << 8) & 0x0F000000u);
    const u32 format = owner_.clutFormat_ & 3;
    const u32 entrySize = format == kGeFormat8888 ? 4 : 2;
    const u8 *bytes = memory_.hostPointer(address + index * entrySize);
    Color color;
    color.r = 0.0f;
    color.g = 0.0f;
    color.b = 0.0f;
    color.a = 1.0f;
    if (bytes == nullptr) {
        return color;
    }
    u32 r = 0, g = 0, b = 0, a = 255;
    decodePixelRgba(bytes, format, &r, &g, &b, &a);
    color.r = r * (1.0f / 255.0f);
    color.g = g * (1.0f / 255.0f);
    color.b = b * (1.0f / 255.0f);
    color.a = a * (1.0f / 255.0f);
    return color;
}

Color GeListRunner::shade(const Vertex &vertex, float u, float v) const {
    Color color;
    if (layout_.colorType == kGeVTypeColNone) {
        // The vertex does not carry a colour of its own, so the colour
        // of the material is used instead. When the lights are on, the
        // light of the world is added to the material's colour.
        const float materialR = (owner_.materialAmbient_ & 0xFF) * (1.0f / 255.0f);
        const float materialG =
            ((owner_.materialAmbient_ >> 8) & 0xFF) * (1.0f / 255.0f);
        const float materialB =
            ((owner_.materialAmbient_ >> 16) & 0xFF) * (1.0f / 255.0f);
        const float materialA = (owner_.materialAlpha_ & 0xFF) * (1.0f / 255.0f);
        if (owner_.lightingEnabled_) {
            const float ambientR = (owner_.ambientColor_ & 0xFF) * (1.0f / 255.0f);
            const float ambientG =
                ((owner_.ambientColor_ >> 8) & 0xFF) * (1.0f / 255.0f);
            const float ambientB =
                ((owner_.ambientColor_ >> 16) & 0xFF) * (1.0f / 255.0f);
            color.r = ambientR * materialR;
            color.g = ambientG * materialG;
            color.b = ambientB * materialB;
            color.a = materialA;
        } else {
            color.r = materialR;
            color.g = materialG;
            color.b = materialB;
            color.a = materialA;
        }
    } else {
        color.r = vertex.r;
        color.g = vertex.g;
        color.b = vertex.b;
        color.a = vertex.a;
    }
    if (owner_.textureEnabled_ && !owner_.clearModeOn()) {
        const Color texel = sampleTexture(u, v);
        // The default texture function modulates the colour.
        color.r *= texel.r;
        color.g *= texel.g;
        color.b *= texel.b;
        color.a *= texel.a;
    }
    return color;
}

void GeListRunner::writePixel(int x, int y, const Color &color, float depth) {
    if (pixels_ == nullptr || stride_ == 0 || bytesPerPixel_ == 0) {
        return;
    }
    if (x < 0 || y < 0 ||
        x < static_cast<int>(owner_.scissorX1_) ||
        x > static_cast<int>(owner_.scissorX2_) ||
        y < static_cast<int>(owner_.scissorY1_) ||
        y > static_cast<int>(owner_.scissorY2_)) {
        return;
    }

    // Clip to the visible display area and mapped framebuffer bounds so that
    // off-screen geometry cannot write outside the active framebuffer.
    if (x >= static_cast<int>(owner_.displayWidth_) ||
        y >= static_cast<int>(owner_.displayHeight_)) {
        return;
    }
    const size_t pixelOffset =
        (static_cast<size_t>(y) * stride_ + static_cast<size_t>(x)) *
        bytesPerPixel_;
    if (pixelOffset + bytesPerPixel_ > fbRemainingBytes_) {
        return;
    }

    // The alpha test.
    if (owner_.alphaTestEnabled_) {
        // Bits 0 to 2 hold the comparison, bits 8 to 15 the value it is
        // compared against and bits 16 to 23 a mask.
        const u32 function = owner_.alphaTest_ & 0x7;
        const u32 reference = (owner_.alphaTest_ >> 8) & 0xFF;
        const u32 alpha = static_cast<u32>(color.a * 255.0f + 0.5f);
        bool pass = false;
        switch (function) {
        case kGeNever: pass = false; break;
        case kGeAlways: pass = true; break;
        case kGeEqual: pass = alpha == reference; break;
        case kGeNotEqual: pass = alpha != reference; break;
        case kGeLess: pass = alpha < reference; break;
        case kGeLessEqual: pass = alpha <= reference; break;
        case kGeGreater: pass = alpha > reference; break;
        case kGeGreaterEqual: pass = alpha >= reference; break;
        default: pass = true; break;
        }
        if (!pass) {
            return;
        }
    }

    u8 *pixel = pixels_ + pixelOffset;
    u32 destinationR = 0;
    u32 destinationG = 0;
    u32 destinationB = 0;
    u32 destinationA = 255;

    // Track normal-mode drawing so that clear-mode strips drawn afterwards
    // do not wipe the scene content.
    if (!owner_.clearModeOn()) {
        owner_.normalDrawnSinceLastClear_ = true;
    }

    // Clear-mode strips drawn after normal-mode scene content must not wipe
    // the framebuffer. If we've drawn in normal mode since the last clear,
    // skip the clear (leave the pixel as-is).
    if (owner_.clearModeOn() && owner_.normalDrawnSinceLastClear_) {
        return;
    }

    decodePixelRgba(pixel, format_, &destinationR, &destinationG, &destinationB,
                    &destinationA);

    const u32 sourceR = static_cast<u32>(color.r * 255.0f + 0.5f);
    const u32 sourceG = static_cast<u32>(color.g * 255.0f + 0.5f);
    const u32 sourceB = static_cast<u32>(color.b * 255.0f + 0.5f);
    const u32 sourceA = static_cast<u32>(color.a * 255.0f + 0.5f);

    // The depth test.
    if (owner_.zTestEnabled_ && depth_ != nullptr && depthStride_ > 0 &&
        !owner_.clearModeOn()) {
        const size_t depthIndex =
            static_cast<size_t>(y) * depthStride_ + static_cast<size_t>(x);
        if ((depthIndex + 1) * sizeof(u16) > depthRemainingBytes_) {
            return;
        }
        const u32 depthValue = static_cast<u32>(std::min(std::max(depth, 0.0f), 65535.0f));
        const u32 function = owner_.zTest_ & 0x7;
        const u16 stored = depth_[depthIndex];
        bool pass = false;
        switch (function) {
        case kGeNever: pass = false; break;
        case kGeAlways: pass = true; break;
        case kGeEqual: pass = depthValue == stored; break;
        case kGeNotEqual: pass = depthValue != stored; break;
        case kGeLess: pass = depthValue < stored; break;
        case kGeLessEqual: pass = depthValue <= stored; break;
        case kGeGreater: pass = depthValue > stored; break;
        case kGeGreaterEqual: pass = depthValue >= stored; break;
        default: pass = true; break;
        }
        if (!pass) {
            return;
        }
        depth_[depthIndex] = static_cast<u16>(depthValue);
    }

    u32 resultR = sourceR;
    u32 resultG = sourceG;
    u32 resultB = sourceB;
    u32 resultA = sourceA;
    if (owner_.clearModeOn()) {
        // In clear mode the engine does not blend and does not texture:
        // it writes the colour of the first vertex. Only the channels
        // the clear mode names are written; the others keep what was
        // in the picture already.
        //
        //   bit 8   the red, green and blue channels
        //   bit 9   the alpha channel
        const u32 mode = owner_.clearMode_;
        resultR = (mode & 0x100) != 0 ? sourceR : destinationR;
        resultG = (mode & 0x100) != 0 ? sourceG : destinationG;
        resultB = (mode & 0x100) != 0 ? sourceB : destinationB;
        resultA = (mode & 0x200) != 0 ? sourceA : destinationA;
    } else if (owner_.alphaBlendEnabled_) {
        // The blend mode register holds the two factors and the
        // equation. The two fixed colour registers hold the colours the
        // fixed factors use.
        //
        //   bits 0 to 3    the factor of the source
        //   bits 4 to 7    the factor of the destination
        //   bits 8 to 10   the equation
        const u32 sourceFactor = owner_.blendMode_ & 0xF;
        const u32 destinationFactor = (owner_.blendMode_ >> 4) & 0xF;
        const u32 equation = (owner_.blendMode_ >> 8) & 7;
        const u32 fixedA = owner_.blendFixedA_ & 0xFFFFFF;
        const u32 fixedB = owner_.blendFixedB_ & 0xFFFFFF;
        const u32 destinationAlpha = destinationA;

        // The factor of the source. The numbers are the ones the
        // hardware uses; zero is the destination's colour and ten is the
        // fixed colour.
        auto sourceFactorValue = [&](u32 source, u32 destination,
                                      u32 alpha) -> u32 {
            switch (sourceFactor) {
            case 0: return destination;
            case 1: return 255 - destination;
            case 2: return alpha;
            case 3: return 255 - alpha;
            case 4: return destinationAlpha;
            case 5: return 255 - destinationAlpha;
            case 6: return alpha * 2;
            case 7: return (255 - alpha) * 2;
            case 8: return destinationAlpha * 2;
            case 9: return (255 - destinationAlpha) * 2;
            case 10: return fixedA & 0xFF;
            default: return source;
            }
        };

        // The factor of the destination. Zero is the source's colour
        // here and ten is the other fixed colour.
        auto destinationFactorValue = [&](u32 source, u32 destination,
                                           u32 alpha) -> u32 {
            switch (destinationFactor) {
            case 0: return source;
            case 1: return 255 - source;
            case 2: return alpha;
            case 3: return 255 - alpha;
            case 4: return destinationAlpha;
            case 5: return 255 - destinationAlpha;
            case 6: return alpha * 2;
            case 7: return (255 - alpha) * 2;
            case 8: return destinationAlpha * 2;
            case 9: return (255 - destinationAlpha) * 2;
            case 10: return fixedB & 0xFF;
            default: return destination;
            }
        };

        u32 sourceWeight = sourceFactorValue(sourceR, destinationR, sourceA);
        u32 destinationWeight =
            destinationFactorValue(sourceR, destinationR, sourceA);

        // The equations that pick one of the two colours do not use the
        // factors at all.
        if (equation >= 3) {
            sourceWeight = 255;
            destinationWeight = 255;
        }

        const u32 mixedR = sourceR * sourceWeight + destinationR * destinationWeight;
        const u32 mixedG = sourceG * sourceWeight + destinationG * destinationWeight;
        const u32 mixedB = sourceB * sourceWeight + destinationB * destinationWeight;

        switch (equation) {
        case 1:
            resultR = mixedR >= destinationR * destinationWeight
                          ? mixedR - destinationR * destinationWeight
                          : 0;
            resultG = mixedG >= destinationG * destinationWeight
                          ? mixedG - destinationG * destinationWeight
                          : 0;
            resultB = mixedB >= destinationB * destinationWeight
                          ? mixedB - destinationB * destinationWeight
                          : 0;
            break;
        case 2:
            resultR = destinationR * destinationWeight >= mixedR
                          ? destinationR * destinationWeight - mixedR
                          : 0;
            resultG = destinationG * destinationWeight >= mixedG
                          ? destinationG * destinationWeight - mixedG
                          : 0;
            resultB = destinationB * destinationWeight >= mixedB
                          ? destinationB * destinationWeight - mixedB
                          : 0;
            break;
        case 3:
            resultR = std::min(sourceR * sourceWeight,
                               destinationR * destinationWeight);
            resultG = std::min(sourceG * sourceWeight,
                               destinationG * destinationWeight);
            resultB = std::min(sourceB * sourceWeight,
                               destinationB * destinationWeight);
            break;
        case 4:
            resultR = std::max(sourceR * sourceWeight,
                               destinationR * destinationWeight);
            resultG = std::max(sourceG * sourceWeight,
                               destinationG * destinationWeight);
            resultB = std::max(sourceB * sourceWeight,
                               destinationB * destinationWeight);
            break;
        case 5:
            resultR = sourceR * sourceWeight >= destinationR * destinationWeight
                          ? sourceR * sourceWeight - destinationR * destinationWeight
                          : destinationR * destinationWeight - sourceR * sourceWeight;
            resultG = sourceG * sourceWeight >= destinationG * destinationWeight
                          ? sourceG * sourceWeight - destinationG * destinationWeight
                          : destinationG * destinationWeight - sourceG * sourceWeight;
            resultB = sourceB * sourceWeight >= destinationB * destinationWeight
                          ? sourceB * sourceWeight - destinationB * destinationWeight
                          : destinationB * destinationWeight - sourceB * sourceWeight;
            break;
        default:
            resultR = mixedR;
            resultG = mixedG;
            resultB = mixedB;
            break;
        }
        // The weights run from zero to 255 and the products can be
        // twice as large, so the result is scaled back down.
        resultR = std::min<u32>(resultR / 255, 255);
        resultG = std::min<u32>(resultG / 255, 255);
        resultB = std::min<u32>(resultB / 255, 255);
        // The engine does not blend the alpha channel: it writes the
        // alpha of the source straight into the picture.
        resultA = sourceA;
    }

    resultR = std::min<u32>(resultR, 255u);
    resultG = std::min<u32>(resultG, 255u);
    resultB = std::min<u32>(resultB, 255u);
    resultA = std::min<u32>(resultA, 255u);
    packPixelRgba(pixel, format_, resultR, resultG, resultB, resultA);
    ++owner_.pixelCount_;
    if (resultR != 0 || resultG != 0 || resultB != 0) {
        ++owner_.brightPixelCount_;
    }
}

void GeListRunner::drawPoint(const Vertex &a) {
    const Color color = shade(a, a.u, a.v);
    writePixel(static_cast<int>(std::floor(a.x)),
               static_cast<int>(std::floor(a.y)), color, a.z);
}

void GeListRunner::drawLine(const Vertex &a, const Vertex &b) {
    const float dx = b.x - a.x;
    const float dy = b.y - a.y;
    const int steps = static_cast<int>(
        std::max(std::abs(dx), std::abs(dy)));
    const int count = steps > 0 ? steps : 1;
    for (int step = 0; step <= count; ++step) {
        const float t = static_cast<float>(step) / static_cast<float>(count);
        Vertex point;
        point.x = a.x + dx * t;
        point.y = a.y + dy * t;
        point.z = a.z + (b.z - a.z) * t;
        point.u = a.u + (b.u - a.u) * t;
        point.v = a.v + (b.v - a.v) * t;
        point.r = a.r + (b.r - a.r) * t;
        point.g = a.g + (b.g - a.g) * t;
        point.b = a.b + (b.b - a.b) * t;
        point.a = a.a + (b.a - a.a) * t;
        const Color color = shade(point, point.u, point.v);
        writePixel(static_cast<int>(std::floor(point.x)),
                   static_cast<int>(std::floor(point.y)), color, point.z);
    }
}

void GeListRunner::drawRectangle(const Vertex &a, const Vertex &b) {
    // A rectangle is given by two corners. The hardware draws it as two
    // triangles, so the colour is spread over the whole rectangle the
    // same way the triangles spread it.
    const float x0 = std::min(a.x, b.x);
    const float x1 = std::max(a.x, b.x);
    const float y0 = std::min(a.y, b.y);
    const float y1 = std::max(a.y, b.y);

    // The two corners of the rectangle, with the colour of the first
    // corner at (x0, y0) and the colour of the second at (x1, y1).
    Vertex corner00 = a;
    Vertex corner11 = b;
    corner00.x = x0;
    corner00.y = y0;
    corner11.x = x1;
    corner11.y = y1;

    // The other two corners take the colours that the two corners of
    // the rectangle have, the way the hardware works them out.
    Vertex corner10 = a;
    corner10.x = x1;
    corner10.y = y0;
    Vertex corner01 = b;
    corner01.x = x0;
    corner01.y = y1;

    drawTriangle(corner00, corner10, corner11);
    drawTriangle(corner00, corner11, corner01);
}

void GeListRunner::clipToScissor(int *left, int *top, int *right,
                                 int *bottom) const {
    // The scissor rectangle is the region the engine may draw in. The
    // frame buffer is the other limit, because the picture outside it
    // does not exist.
    int lowX = static_cast<int>(owner_.scissorX1_);
    int lowY = static_cast<int>(owner_.scissorY1_);
    int highX = static_cast<int>(owner_.scissorX2_);
    int highY = static_cast<int>(owner_.scissorY2_);
    if (stride_ != 0) {
        highX = std::min(highX, static_cast<int>(stride_) - 1);
    }
    highY = std::min(highY, static_cast<int>(owner_.displayHeight_) - 1);

    if (*left < lowX) {
        *left = lowX;
    }
    if (*top < lowY) {
        *top = lowY;
    }
    if (*right > highX) {
        *right = highX;
    }
    if (*bottom > highY) {
        *bottom = highY;
    }
}

// Clips one triangle against the view frustum in normalised device
// coordinates, then applies the viewport transform to each surviving
// vertex and draws every output triangle.
//
// Sutherland-Hodgman clipping is applied against the six NDC planes:
// -1 <= ndcX <= 1, -1 <= ndcY <= 1, -1 <= ndcZ <= 1. A triangle that lies
// entirely outside any plane is dropped; one that crosses a plane is split
// into one or more smaller triangles. All vertex attributes (colour,
// texture coordinates, inverseW) are interpolated at the clip points.
//
// The output vertices are already viewport-transformed, so drawTriangle
// can be called on them directly.
void GeListRunner::clipAndDrawTriangle(const Vertex &a, const Vertex &b,
                                       const Vertex &c) {
    // A triangle with a coordinate that is not a number has no shape.
    if (!std::isfinite(a.ndcX) || !std::isfinite(a.ndcY) || !std::isfinite(a.ndcZ) ||
        !std::isfinite(b.ndcX) || !std::isfinite(b.ndcY) || !std::isfinite(b.ndcZ) ||
        !std::isfinite(c.ndcX) || !std::isfinite(c.ndcY) || !std::isfinite(c.ndcZ)) {
        return;
    }

    // Each clip plane: the "inside" test and the interpolation factor for
    // an edge crossing the plane. inside(p) is true when p is on the
    // visible side of the plane. t is the fraction along the edge from s
    // to e at which the plane is crossed (0 = at s, 1 = at e).
    struct ClipPlane {
        bool (*inside)(float ndcX, float ndcY, float ndcZ);
        float (*t)(const Vertex &s, const Vertex &e);
    };

    auto insideLeft = [](float x, float, float) { return x >= -1.0f; };
    auto insideRight = [](float x, float, float) { return x <= 1.0f; };
    auto insideBottom = [](float, float y, float) { return y >= -1.0f; };
    auto insideTop = [](float, float y, float) { return y <= 1.0f; };
    auto insideNear = [](float, float, float z) { return z >= -1.0f; };
    auto insideFar = [](float, float, float z) { return z <= 1.0f; };

    auto tLeft = [](const Vertex &s, const Vertex &e) {
        return (-1.0f - s.ndcX) / (e.ndcX - s.ndcX);
    };
    auto tRight = [](const Vertex &s, const Vertex &e) {
        return (1.0f - s.ndcX) / (e.ndcX - s.ndcX);
    };
    auto tBottom = [](const Vertex &s, const Vertex &e) {
        return (-1.0f - s.ndcY) / (e.ndcY - s.ndcY);
    };
    auto tTop = [](const Vertex &s, const Vertex &e) {
        return (1.0f - s.ndcY) / (e.ndcY - s.ndcY);
    };
    auto tNear = [](const Vertex &s, const Vertex &e) {
        return (-1.0f - s.ndcZ) / (e.ndcZ - s.ndcZ);
    };
    auto tFar = [](const Vertex &s, const Vertex &e) {
        return (1.0f - s.ndcZ) / (e.ndcZ - s.ndcZ);
    };

    const ClipPlane planes[6] = {
        {insideLeft, tLeft},
        {insideRight, tRight},
        {insideBottom, tBottom},
        {insideTop, tTop},
        {insideNear, tNear},
        {insideFar, tFar},
    };

    // Interpolates vertex e toward s by fraction t (t=0 -> s, t=1 -> e),
    // for the attributes that survive clipping.
    auto interpolate = [](const Vertex &s, const Vertex &e, float t,
                          Vertex &out) {
        const float invT = 1.0f - t;
        out.ndcX = s.ndcX * invT + e.ndcX * t;
        out.ndcY = s.ndcY * invT + e.ndcY * t;
        out.ndcZ = s.ndcZ * invT + e.ndcZ * t;
        out.u = s.u * invT + e.u * t;
        out.v = s.v * invT + e.v * t;
        out.r = s.r * invT + e.r * t;
        out.g = s.g * invT + e.g * t;
        out.b = s.b * invT + e.b * t;
        out.a = s.a * invT + e.a * t;
        out.inverseW = s.inverseW * invT + e.inverseW * t;
    };

    // Sutherland-Hodgman: clip the input vertex list against each plane in
    // turn, producing a new list for the next plane.
    std::vector<Vertex> output = {a, b, c};
    for (const ClipPlane &plane : planes) {
        if (output.empty()) {
            break;
        }
        std::vector<Vertex> input = std::move(output);
        output.clear();
        const size_t count = input.size();
        for (size_t i = 0; i < count; ++i) {
            const Vertex &current = input[i];
            const Vertex &next = input[(i + 1) % count];
            const bool currentIn = plane.inside(current.ndcX, current.ndcY,
                                                current.ndcZ);
            const bool nextIn = plane.inside(next.ndcX, next.ndcY, next.ndcZ);
            if (currentIn) {
                if (nextIn) {
                    // Both inside: keep the next vertex.
                    output.push_back(next);
                } else {
                    // Leaving the visible region: emit the intersection.
                    const float t = plane.t(current, next);
                    Vertex clipped;
                    interpolate(current, next, t, clipped);
                    output.push_back(clipped);
                }
            } else if (nextIn) {
                // Entering the visible region: emit the intersection, then
                // the next vertex.
                const float t = plane.t(current, next);
                Vertex clipped;
                interpolate(current, next, t, clipped);
                output.push_back(clipped);
                output.push_back(next);
            }
            // Both outside: emit nothing.
        }
    }

    // Draw every surviving triangle from the clipped polygon. A polygon
    // with n vertices produces n-2 triangles by fanning from the first.
    for (size_t i = 1; i + 1 < output.size(); ++i) {
        Vertex v0 = output[0];
        Vertex v1 = output[i];
        Vertex v2 = output[i + 1];
        // Apply the viewport transform to the NDC coordinates.
        v0.x = owner_.viewportXScale_ * v0.ndcX + owner_.viewportXCenter_ -
               owner_.offsetX_;
        v0.y = owner_.viewportYScale_ * v0.ndcY + owner_.viewportYCenter_ -
               owner_.offsetY_;
        v0.z = owner_.viewportZScale_ * v0.ndcZ + owner_.viewportZCenter_;
        v1.x = owner_.viewportXScale_ * v1.ndcX + owner_.viewportXCenter_ -
               owner_.offsetX_;
        v1.y = owner_.viewportYScale_ * v1.ndcY + owner_.viewportYCenter_ -
               owner_.offsetY_;
        v1.z = owner_.viewportZScale_ * v1.ndcZ + owner_.viewportZCenter_;
        v2.x = owner_.viewportXScale_ * v2.ndcX + owner_.viewportXCenter_ -
               owner_.offsetX_;
        v2.y = owner_.viewportYScale_ * v2.ndcY + owner_.viewportYCenter_ -
               owner_.offsetY_;
        v2.z = owner_.viewportZScale_ * v2.ndcZ + owner_.viewportZCenter_;
        drawTriangle(v0, v1, v2);
    }
}

void GeListRunner::drawTriangle(const Vertex &a, const Vertex &b, const Vertex &c) {
    // A triangle with a coordinate that is not a number has no shape, and
    // the engine drops it.
    if (!std::isfinite(a.x) || !std::isfinite(a.y) || !std::isfinite(a.z) ||
        !std::isfinite(b.x) || !std::isfinite(b.y) || !std::isfinite(b.z) ||
        !std::isfinite(c.x) || !std::isfinite(c.y) || !std::isfinite(c.z)) {
        return;
    }

    // The sign of the area tells us which way the triangle points.
    const float area = (b.x - a.x) * (c.y - a.y) - (c.x - a.x) * (b.y - a.y);
    if (area == 0.0f) {
        return;
    }
    // The engine throws away the triangles that face away from the
    // camera, but only when it draws triangles. Points, lines and
    // rectangles are always drawn, and so is everything drawn while
    // the engine is in its clear mode.
    const bool culling = owner_.cullFaceEnabled_ && (owner_.clearMode_ & 1) == 0 &&
                         drawPrimitive_ >= kGePrimTriangles &&
                         drawPrimitive_ != kGePrimRectangles;
    if (culling) {
        // The sign of the area tells us which way the triangle points.
        // The screen's y axis points down, so a triangle whose area is
        // positive is wound clockwise.
        const bool clockwise = area > 0.0f;
        if ((owner_.cull_ & 1) != 0) {
            // The engine throws away the counter-clockwise triangles.
            if (!clockwise) {
                ++owner_.culledCount_;
                return;
            }
        } else {
            // The engine throws away the clockwise triangles.
            if (clockwise) {
                ++owner_.culledCount_;
                return;
            }
        }
    }

    // The bounding box is clamped before it is turned into integers: a
    // vertex of a strip that runs off the end of its buffer can hold a
    // coordinate far beyond what an integer can take, and converting that
    // is undefined. Anything this far out is off the screen anyway, and
    // the scissor rectangle clips the box below.
    const float limit = 1.0e6f;
    auto clamp = [limit](float value) {
        return value < -limit ? -limit : (value > limit ? limit : value);
    };
    const int minX = static_cast<int>(std::floor(clamp(std::min(a.x, std::min(b.x, c.x)))));
    const int maxX = static_cast<int>(std::ceil(clamp(std::max(a.x, std::max(b.x, c.x)))));
    const int minY = static_cast<int>(std::floor(clamp(std::min(a.y, std::min(b.y, c.y)))));
    const int maxY = static_cast<int>(std::ceil(clamp(std::max(a.y, std::max(b.y, c.y)))));
    if (minX > maxX || minY > maxY) {
        return;
    }

    // The engine only draws inside the scissor rectangle, so the pixels
    // outside it do not have to be walked over. Without this a triangle
    // that reaches past the screen would take a very long time.
    int left = minX;
    int top = minY;
    int right = maxX;
    int bottom = maxY;
    clipToScissor(&left, &top, &right, &bottom);
    // Clip to the display area in addition to the scissor rectangle, so that
    // geometry drawn with screen-space coordinates (e.g. from rectangles)
    // cannot write outside the visible framebuffer.
    if (left < 0) {
        left = 0;
    }
    if (top < 0) {
        top = 0;
    }
    if (right >= static_cast<int>(owner_.displayWidth_)) {
        right = static_cast<int>(owner_.displayWidth_) - 1;
    }
    if (bottom >= static_cast<int>(owner_.displayHeight_)) {
        bottom = static_cast<int>(owner_.displayHeight_) - 1;
    }
    if (left > right || top > bottom) {
        return;
    }

    const float inverseArea = 1.0f / area;
    if (!owner_.rasterise_) {
        // The caller asked for the frames to be skipped, so the pixels the
        // triangle covers are counted but not shaded.
        owner_.pixelCount_ += static_cast<u64>(right - left + 1) *
                              static_cast<u64>(bottom - top + 1);
        return;
    }
    for (int y = top; y <= bottom; ++y) {
        for (int x = left; x <= right; ++x) {
            const float px = static_cast<float>(x) + 0.5f;
            const float py = static_cast<float>(y) + 0.5f;
            const float w0 = ((b.x - a.x) * (py - a.y) - (px - a.x) * (b.y - a.y)) *
                             inverseArea;
            const float w1 = ((px - a.x) * (c.y - a.y) - (c.x - a.x) * (py - a.y)) *
                             inverseArea;
            const float w2 = 1.0f - w0 - w1;
            if (w0 < 0.0f || w1 < 0.0f || w2 < 0.0f) {
                continue;
            }

            Vertex point;
            point.x = px;
            point.y = py;
            point.z = a.z * w0 + b.z * w1 + c.z * w2;
            point.r = a.r * w0 + b.r * w1 + c.r * w2;
            point.g = a.g * w0 + b.g * w1 + c.g * w2;
            point.b = a.b * w0 + b.b * w1 + c.b * w2;
            point.a = a.a * w0 + b.a * w1 + c.a * w2;

            // The texture coordinates are interpolated with the depth
            // taken into account, so that they stay correct on the
            // triangles that lie at an angle.
            const float inverseW = a.inverseW * w0 + b.inverseW * w1 +
                                   c.inverseW * w2;
            if (inverseW != 0.0f) {
                point.u = (a.u * a.inverseW * w0 + b.u * b.inverseW * w1 +
                           c.u * c.inverseW * w2) /
                          inverseW;
                point.v = (a.v * a.inverseW * w0 + b.v * b.inverseW * w1 +
                           c.v * c.inverseW * w2) /
                          inverseW;
            }

            const Color color = shade(point, point.u, point.v);
            writePixel(x, y, color, point.z);
        }
    }
}

void GeListRunner::draw(u32 primitive, u32 count) {
    if (count == 0) {
        return;
    }

    // The engine only throws away the back faces of triangles. Points,
    // lines and rectangles are always drawn, and so is everything that
    // is drawn while the engine is in its clear mode.
    drawPrimitive_ = primitive;
    // Normal-mode drawing means scene content is being produced. Clear-mode
    // strips drawn after this must not wipe the framebuffer.
    if (owner_.clearMode_ == 0) {
        owner_.normalDrawnSinceLastClear_ = true;
    }

    // The vertices the draw reads.
    std::vector<Vertex> vertices;
    vertices.reserve(count);
    // The vertex type says whether the draw reads its vertices through
    // an index list.
    const bool indexed = ((vertexType_ >> 11) & 3) != 0;
    for (u32 index = 0; index < count; ++index) {
        u32 address = vertexAddress_ + index * layout_.size;
        if (indexed) {
            const u32 indexType = (vertexType_ >> 11) & 3;
            const u8 *bytes = memory_.hostPointer(indexAddress_ + index * (indexType == 1 ? 1 : 2));
            if (bytes == nullptr) {
                break;
            }
            u32 value = 0;
            if (indexType == 1) {
                value = bytes[0];
            } else {
                value = readLE16(bytes);
            }
            address = vertexAddress_ + value * layout_.oneSize;
        }
        Vertex vertex;
        readVertex(address, layout_, &vertex);
        transform(&vertex);
        vertices.push_back(vertex);
    }

    if (trace_) {
        std::printf("ge: draw prim %u count %u vertex 0x%08X type 0x%08X "
                    "size %u through %d\n",
                    primitive, count, vertexAddress_, vertexType_,
                    layout_.size, layout_.through ? 1 : 0);
        const u8 *raw = memory_.hostPointer(vertexAddress_);
        if (raw != nullptr) {
            std::printf("ge:   raw:");
            for (int index = 0; index < 24; ++index) {
                std::printf(" %02X", raw[index]);
            }
            std::printf("\n");
        } else {
            std::printf("ge:   raw: not mapped\n");
        }
        for (size_t index = 0; index < vertices.size() && index < 8; ++index) {
            const Vertex &vertex = vertices[index];
            std::printf("ge:   vertex %zu at %.2f %.2f %.2f colour %.2f %.2f "
                        "%.2f %.2f uv %.3f %.3f\n",
                        index, vertex.x, vertex.y, vertex.z, vertex.r, vertex.g,
                        vertex.b, vertex.a, vertex.u, vertex.v);
        }
        // The matrices the draw used, so that a vertex that lands in the
        // wrong place can be traced back to the transform that moved it.
        std::printf("ge:   world");
        for (int index = 0; index < 12; ++index) {
            std::printf(" %.3f", owner_.worldMatrix_[index]);
        }
        std::printf("\nge:   view ");
        for (int index = 0; index < 12; ++index) {
            std::printf(" %.3f", owner_.viewMatrix_[index]);
        }
        std::printf("\nge:   proj ");
        for (int index = 0; index < 16; ++index) {
            std::printf(" %.3f", owner_.projectionMatrix_[index]);
        }
        std::printf("\n");
    }

    if (owner_.clearModeOn() && !vertices.empty()) {
        // In clear mode the whole draw takes the colour of the first
        // vertex: the colour is not spread over the shape.
        const Vertex &first = vertices.front();
        for (Vertex &vertex : vertices) {
            vertex.r = first.r;
            vertex.g = first.g;
            vertex.b = first.b;
            vertex.a = first.a;
        }
    }

    auto emitTriangle = [&](const Vertex &v0, const Vertex &v1, const Vertex &v2) {
        // Through-mode vertices are already in screen space and do not have
        // valid NDC coordinates; routing them through clipAndDrawTriangle
        // collapses every vertex to (0, 0, 0).
        if (layout_.through) {
            drawTriangle(v0, v1, v2);
        } else {
            clipAndDrawTriangle(v0, v1, v2);
        }
    };

    switch (primitive) {
    case kGePrimPoints:        for (const Vertex &vertex : vertices) {
            drawPoint(vertex);
        }
        break;    case kGePrimLines:
        for (size_t index = 0; index + 1 < vertices.size(); index += 2) {
            drawLine(vertices[index], vertices[index + 1]);
        }
        break;
    case kGePrimLineStrip:
        for (size_t index = 0; index + 1 < vertices.size(); ++index) {
            drawLine(vertices[index], vertices[index + 1]);
        }
        break;
    case kGePrimTriangles:
        for (size_t index = 0; index + 2 < vertices.size(); index += 3) {
            emitTriangle(vertices[index], vertices[index + 1],
                         vertices[index + 2]);
        }
        break;
    case kGePrimTriangleStrip:
        for (size_t index = 0; index + 2 < vertices.size(); ++index) {
            if ((index & 1) != 0) {
                emitTriangle(vertices[index + 1], vertices[index],
                             vertices[index + 2]);
            } else {
                emitTriangle(vertices[index], vertices[index + 1],
                             vertices[index + 2]);
            }
        }
        break;
    case kGePrimTriangleFan:
        for (size_t index = 1; index + 1 < vertices.size(); ++index) {
            emitTriangle(vertices[0], vertices[index], vertices[index + 1]);
        }
        break;
    case kGePrimRectangles:
        for (size_t index = 0; index + 1 < vertices.size(); index += 2) {
            drawRectangle(vertices[index], vertices[index + 1]);
        }
        break;
    default:
        break;
    }

    // The vertex address moves on by the vertices the draw used.
    if (!indexed) {
        vertexAddress_ += count * layout_.size;
    }
    owner_.vertexAddress_ = vertexAddress_;
}

void GeListRunner::run(u32 startPc, u32 stopPc, std::vector<u32> *stack,
                       bool *stalled) {
    ++gListIndex;
    pc_ = startPc;
    stack_ = stack;
    *stalled = false;
    ended_ = false;
    vertexAddress_ = owner_.vertexAddress_;
    indexAddress_ = owner_.indexAddress_;
    vertexType_ = owner_.vertexType_;
    layout_ = vertexLayout();
    trace_ = traceEnabled();

    // The framebuffer the list draws into.
    pixels_ = owner_.framebufferAddress_ != 0
                  ? memory_.hostPointer(owner_.framebufferAddress_)
                  : nullptr;
    fbRemainingBytes_ = pixels_ != nullptr
                            ? remainingRegionBytes(memory_, owner_.framebufferAddress_)
                            : 0;
    stride_ = owner_.framebufferWidth_;
    format_ = owner_.framebufferFormat_;
    bytesPerPixel_ = format_ < 3 ? 2 : 4;
    depth_ = owner_.zbufferAddress_ != 0
                 ? reinterpret_cast<u16 *>(memory_.hostPointer(owner_.zbufferAddress_))
                 : nullptr;
    depthRemainingBytes_ = depth_ != nullptr
                               ? remainingRegionBytes(memory_, owner_.zbufferAddress_)
                               : 0;
    depthStride_ = owner_.zbufferWidth_;

    if (trace_) {
        ++gTracedLists;
        std::printf("ge: list at 0x%08X, framebuffer 0x%08X stride %u format %u\n",
                    startPc, owner_.framebufferAddress_, owner_.framebufferWidth_,
                    owner_.framebufferFormat_);
    }

    const int guard = 1 << 20;
    for (int step = 0; step < guard; ++step) {
        // The engine stops at the stall address. A list the game fills in
        // after it queued it waits there until the game moves the stall
        // address on.
        if (stopPc != 0 && pc_ == stopPc) {
            *stalled = true;
            owner_.vertexAddress_ = vertexAddress_;
            owner_.indexAddress_ = indexAddress_;
            return;
        }
        const u8 *bytes = memory_.hostPointer(pc_);
        if (bytes == nullptr) {
            std::printf("ge: pc 0x%08X is not mapped, the list stops there\n", pc_);
            owner_.vertexAddress_ = vertexAddress_;
            owner_.indexAddress_ = indexAddress_;
            return;
        }
        const u32 word = readLE32(bytes);
        const u32 command = word >> 24;
        const u32 data = word & 0x00FFFFFF;
        if (trace_) {
            std::printf("ge: %08X  %08X  cmd=%02X data=%06X\n", pc_, word,
                        command, data);
        }
        pc_ += 4;
        ++owner_.commandCount_;

        switch (command) {
        case kGeNop:
        case kGeNopFF:
            break;
        case kGeVaddr:
            vertexAddress_ = relativeAddress(data);
            owner_.vertexAddress_ = vertexAddress_;
            break;
        case kGeIaddr:
            indexAddress_ = relativeAddress(data);
            owner_.indexAddress_ = indexAddress_;
            break;
        case kGePrim: {
            const u32 count = data & 0xFFFF;
            primitive_ = (data >> 16) & 7;
            layout_ = vertexLayout();
            draw(primitive_, count);
            ++owner_.drawCount_;
            break;
        }
        case kGeJump:
            pc_ = relativeAddress(data & 0x00FFFFFC);
            break;
        case kGeBJump:
            pc_ = relativeAddress(data & 0x00FFFFFC);
            owner_.vertexAddress_ = vertexAddress_;
            owner_.indexAddress_ = indexAddress_;
            return;
        case kGeCall:
            stack_->push_back(pc_);
            pc_ = relativeAddress(data & 0x00FFFFFC);
            break;
        case kGeRet:
            if (stack_->empty()) {
                owner_.vertexAddress_ = vertexAddress_;
                owner_.indexAddress_ = indexAddress_;
                return;
            }
            pc_ = stack_->back();
            stack_->pop_back();
            break;
        case kGeEnd:
            owner_.vertexAddress_ = vertexAddress_;
            owner_.indexAddress_ = indexAddress_;
            ended_ = true;
            return;
        case kGeFinish:
            break;
        case kGeSignal:
            break;
        case kGeBase:
            owner_.base_ = data & 0x000F0000u;
            break;
        case kGeVertexType:
            owner_.vertexType_ = data;
            vertexType_ = data;
            layout_ = vertexLayout();
            break;
        case kGeOffsetAddr:
            // The offset is the command's own data, shifted up by eight
            // bits. It is the base the relative addresses are counted
            // from.
            owner_.offsetAddress_ = data << 8;
            break;
        case kGeOrigin:
            // The origin becomes the base of the relative addresses. It
            // is the address the command itself sits at.
            owner_.offsetAddress_ = pc_ - 4;
            break;
        case kGeRegion1:
            owner_.regionX1_ = data & 0x3FF;
            owner_.regionY1_ = (data >> 10) & 0x3FF;
            break;
        case kGeRegion2:
            owner_.regionX2_ = data & 0x3FF;
            owner_.regionY2_ = (data >> 10) & 0x3FF;
            break;
        case kGeScissor1:
            owner_.scissorX1_ = data & 0x3FF;
            owner_.scissorY1_ = (data >> 10) & 0x3FF;
            break;
        case kGeScissor2:
            owner_.scissorX2_ = data & 0x3FF;
            owner_.scissorY2_ = (data >> 10) & 0x3FF;
            break;
        case kGeDepthClipEnable:
            owner_.depthClipEnabled_ = (data & 1) != 0;
            break;
        case kGeCullFaceEnable:
            owner_.cullFaceEnabled_ = (data & 1) != 0;
            break;
        case kGeTextureMapEnable:
            owner_.textureEnabled_ = (data & 1) != 0;
            break;
        case kGeDitherEnable:
            owner_.ditherEnabled_ = (data & 1) != 0;
            break;
        case kGeAlphaBlendEnable:
            owner_.alphaBlendEnabled_ = (data & 1) != 0;
            break;
        case kGeAlphaTestEnable:
            owner_.alphaTestEnabled_ = (data & 1) != 0;
            break;
        case kGeZTestEnable:
            owner_.zTestEnabled_ = (data & 1) != 0;
            break;
        case kGeShadeMode:
            owner_.shadeMode_ = data & 1;
            break;
        case kGeCull:
            owner_.cull_ = data & 3;
            break;
        case kGeBoneMatrixNumber: {
            // The bone matrices follow the command as a run of data
            // words. The port does not skin the vertices, but the run
            // still has to be stepped over, or the list would lose its
            // place.
            u32 index = data & 0x7F;
            u32 count = 0;
            while (count < 96 - index) {
                const u8 *next = memory_.hostPointer(pc_);
                if (next == nullptr) {
                    break;
                }
                const u32 word2 = readLE32(next);
                if ((word2 >> 24) != kGeBoneMatrixData) {
                    break;
                }
                pc_ += 4;
                ++count;
            }
            break;
        }
        case kGeWorldMatrixNumber: {
            u32 index = data & 0xF;
            u32 count = 0;
            while (count < 12 - index) {
                const u8 *next = memory_.hostPointer(pc_);
                if (next == nullptr) {
                    break;
                }
                const u32 word2 = readLE32(next);
                if ((word2 >> 24) != kGeWorldMatrixData) {
                    break;
                }
                const u32 bits = (word2 & 0x00FFFFFF) << 8;
                float value = 0.0f;
                std::memcpy(&value, &bits, sizeof(value));
                owner_.worldMatrix_[index + count] = value;
                pc_ += 4;
                ++count;
            }
            break;
        }
        case kGeViewMatrixNumber: {
            u32 index = data & 0xF;
            u32 count = 0;
            while (count < 12 - index) {
                const u8 *next = memory_.hostPointer(pc_);
                if (next == nullptr) {
                    break;
                }
                const u32 word2 = readLE32(next);
                if ((word2 >> 24) != kGeViewMatrixData) {
                    break;
                }
                const u32 bits = (word2 & 0x00FFFFFF) << 8;
                float value = 0.0f;
                std::memcpy(&value, &bits, sizeof(value));
                owner_.viewMatrix_[index + count] = value;
                pc_ += 4;
                ++count;
            }
            if (trace_) {
                std::printf("ge: view set");
                for (int i = 0; i < 12; ++i) {
                    std::printf(" %.3f", owner_.viewMatrix_[i]);
                }
                std::printf("\n");
            }
            break;
        }
        case kGeProjMatrixNumber: {
            // The projection matrix is a full four by four matrix, so
            // it has sixteen numbers in it. The world, the view and the
            // texture matrices only have twelve.
            u32 index = data & 0xF;
            u32 count = 0;
            while (count < 16 - index) {
                const u8 *next = memory_.hostPointer(pc_);
                if (next == nullptr) {
                    break;
                }
                const u32 word2 = readLE32(next);
                if ((word2 >> 24) != kGeProjMatrixData) {
                    break;
                }
                const u32 bits = (word2 & 0x00FFFFFF) << 8;
                float value = 0.0f;
                std::memcpy(&value, &bits, sizeof(value));
                owner_.projectionMatrix_[index + count] = value;
                pc_ += 4;
                ++count;
            }
            break;
        }
        case kGeTgenMatrixNumber: {
            u32 index = data & 0xF;
            u32 count = 0;
            while (count < 12 - index) {
                const u8 *next = memory_.hostPointer(pc_);
                if (next == nullptr) {
                    break;
                }
                const u32 word2 = readLE32(next);
                if ((word2 >> 24) != kGeTgenMatrixData) {
                    break;
                }
                const u32 bits = (word2 & 0x00FFFFFF) << 8;
                float value = 0.0f;
                std::memcpy(&value, &bits, sizeof(value));
                owner_.textureMatrix_[index + count] = value;
                pc_ += 4;
                ++count;
            }
            break;
        }
        case kGeViewportXScale:
            owner_.viewportXScale_ = float24(data);
            break;
        case kGeViewportYScale:
            owner_.viewportYScale_ = float24(data);
            break;
        case kGeViewportZScale:
            owner_.viewportZScale_ = float24(data);
            break;
        case kGeViewportXCenter:
            owner_.viewportXCenter_ = float24(data);
            break;
        case kGeViewportYCenter:
            owner_.viewportYCenter_ = float24(data);
            break;
        case kGeViewportZCenter:
            owner_.viewportZCenter_ = float24(data);
            break;
        case kGeOffsetX:
            owner_.offsetX_ = static_cast<float>(data & 0xFFFF) / 16.0f;
            break;
        case kGeOffsetY:
            owner_.offsetY_ = static_cast<float>(data & 0xFFFF) / 16.0f;
            break;
        case kGeTexScaleU:
            owner_.textureScaleU_ = float24(data);
            break;
        case kGeTexScaleV:
            owner_.textureScaleV_ = float24(data);
            break;
        case kGeTexOffsetU:
            owner_.textureOffsetU_ = float24(data);
            break;
        case kGeTexOffsetV:
            owner_.textureOffsetV_ = float24(data);
            break;
        case kGeFrameBufferPointer:
            // The pointer is an offset into the video RAM. Only the low
            // bits count; the rest of the address is the window the
            // video RAM sits in.
            owner_.framebufferAddress_ =
                Memory::kVramBase + (data & 0x001FFFF0u);
            pixels_ = owner_.framebufferAddress_ != 0
                          ? memory_.hostPointer(owner_.framebufferAddress_)
                          : nullptr;
            fbRemainingBytes_ =
                pixels_ != nullptr
                    ? remainingRegionBytes(memory_, owner_.framebufferAddress_)
                    : 0;
            break;
        case kGeFrameBufferWidth:
            owner_.framebufferWidth_ = data & 0x000007FCu;
            stride_ = owner_.framebufferWidth_;
            break;
        case kGeZBufferPointer:
            owner_.zbufferAddress_ = Memory::kVramBase + (data & 0x001FFFF0u);
            depth_ = owner_.zbufferAddress_ != 0
                         ? reinterpret_cast<u16 *>(
                               memory_.hostPointer(owner_.zbufferAddress_))
                         : nullptr;
            depthRemainingBytes_ =
                depth_ != nullptr
                    ? remainingRegionBytes(memory_, owner_.zbufferAddress_)
                    : 0;
            break;
        case kGeZBufferWidth:
            owner_.zbufferWidth_ = data & 0x000007FCu;
            depthStride_ = owner_.zbufferWidth_;
            break;
        case kGeFrameBufferPixelFormat:
            owner_.framebufferFormat_ = data & 0xFF;
            format_ = owner_.framebufferFormat_;
            bytesPerPixel_ = format_ < 3 ? 2 : 4;
            break;
        case kGeClearMode:
            // This only stores the register: PPSSPP's Execute_ClearMode does
            // nothing else, the clear happens when a draw runs in clear mode.
            owner_.clearMode_ = data;
            break;
        case kGeAlphaTest:
            // This command only carries the comparison; whether the test
            // runs at all is a separate register (0x22).
            owner_.alphaTest_ = data;
            break;
        case kGeZTest:
            owner_.zTest_ = data;
            break;
        case kGeBlendMode:
            owner_.blendMode_ = data;
            break;
        case kGeBlendFixedA:
            owner_.blendFixedA_ = data;
            break;
        case kGeBlendFixedB:
            owner_.blendFixedB_ = data;
            break;
        case kGeTextureAddress0 ... kGeTextureAddress7: {
            const u32 level = command - kGeTextureAddress0;
            // The command carries the low part of the address. The top
            // four bits come from the buffer width, which is why the
            // value is kept as it is here.
            owner_.textures_[level].address = data;
            break;
        }
        case kGeTextureBufferWidth0 ... kGeTextureBufferWidth7: {
            const u32 level = command - kGeTextureBufferWidth0;
            owner_.textures_[level].bufferWidth = data;
            break;
        }
        case kGeTextureSize0 ... kGeTextureSize7: {
            const u32 level = command - kGeTextureSize0;
            // The size of the texture is a pair of powers of two.
            owner_.textures_[level].width = 1u << (data & 0xF);
            owner_.textures_[level].height = 1u << ((data >> 8) & 0xF);
            break;
        }
        case kGeTextureFormat:
            owner_.textures_[0].format = data & 0xFF;
            break;
        case kGeClutFormat:
            owner_.clutFormat_ = data & 3;
            break;
        case kGeTextureMapMode:
            owner_.textures_[0].mapMode = data;
            break;
        case kGeTextureFilter:
            owner_.textures_[0].filter = data;
            break;
        case kGeTextureWrap:
            owner_.textures_[0].wrap = data;
            break;
        case kGeTextureLevel:
            owner_.textures_[0].level = data;
            break;
        case kGeTextureFunction:
            owner_.textures_[0].function = data;
            break;
        case kGeTextureEnvironmentColor:
            owner_.textures_[0].environmentColor = data;
            break;
        case kGeClutAddress:
            owner_.clutAddress_ = data;
            break;
        case kGeClutAddressUpper:
            owner_.clutAddressUpper_ = data;
            break;
        case kGeLightingEnable:
            owner_.lightingEnabled_ = (data & 1) != 0;
            break;
        case kGeMaterialEmissive:
            owner_.materialEmissive_ = data & 0xFFFFFF;
            break;
        case kGeMaterialAmbient:
            owner_.materialAmbient_ = data & 0xFFFFFF;
            break;
        case kGeMaterialDiffuse:
            owner_.materialDiffuse_ = data & 0xFFFFFF;
            break;
        case kGeMaterialSpecular:
            owner_.materialSpecular_ = data & 0xFFFFFF;
            break;
        case kGeMaterialAlpha:
            owner_.materialAlpha_ = data & 0xFF;
            break;
        case kGeAmbientColor:
            owner_.ambientColor_ = data & 0xFFFFFF;
            break;
        case kGeAmbientAlpha:
            owner_.ambientAlpha_ = data & 0xFF;
            break;
        case kGeLightEnable0 ... kGeLightEnable3:
        case kGeMaterialUpdate:
        case kGeMaterialSpecularCoef:
        case kGeLightMode:
        case kGeLightType0 ... kGeLightColor3:
        case kGeMorphWeight0 ... kGeMorphWeight7:
        case kGePatchDivision ... kGePatchFacing:
        case kGeReverseNormal:
        case kGeFogEnable:
        case kGeFog1 ... kGeFogColor:
        case kGeTextureLodSlope:
        case kGeTextureShade:
        case kGeTextureMode:
        case kGeLoadClut:
        case kGeTextureFlush:
        case kGeTextureSync:
        case kGeAntiAliasEnable:
        case kGePatchCullEnable:
        case kGeColorTestEnable:
        case kGeLogicOpEnable:
        case kGeStencilTestEnable:
        case kGeStencilTest:
        case kGeStencilOp:
        case kGeColorTest:
        case kGeColorRef:
        case kGeColorTestMask:
        case kGeMinZ:
        case kGeMaxZ:
        case kGeDither0 ... kGeDither3:
        case kGeLogicOp:
        case kGeZWriteDisable:
        case kGeMaskRgb:
        case kGeMaskAlpha:
        case kGeTransferStart ... kGeTransferSize:
        case kGeTransferSource ... kGeTransferDestinationWidth:
        case kGeBoundingBox:
        case kGeUnknownD1:
        case kGeUnknownEF:
            // The commands the port knows about but does not act on
            // yet: the lights, the materials, the transfers and the
            // patches. They are counted separately from the commands
            // the port does not know at all.
            ++owner_.ignoredCount_;
            break;
        default:
            // A command the port does not know.
            ++owner_.unknownCount_;
            if (trace_) {
                std::printf("ge: unknown command %02X at 0x%08X\n", command,
                            pc_ - 4);
            }
            break;
        }
    }
}

void GeContext::runList(u32 address) {
    // Runs a list that is not part of the queue, from the start to the
    // end. The tests use it.
    DisplayList list;
    list.address = address & 0x0FFFFFFFu;
    list.pc = list.address;
    list.stall = 0;
    list.state = kGeListRunning;
    GeListRunner runner(*this, memory_);
    bool stalled = false;
    runner.run(list.pc, 0, &list.stack, &stalled);
}

int GeContext::enqueueList(u32 address, u32 stall, u32 callbackId,
                           u32 optParamAddr, bool head) {
    (void)optParamAddr;

    // The engine's lists are numbered, and a list that has finished can
    // be used again. The game keeps the number of the list it is
    // building and hands it back when it moves the stall address on.
    int id = -1;
    for (size_t index = 0; index < lists_.size(); ++index) {
        if (lists_[index].state == kGeListNone) {
            id = static_cast<int>(index);
            break;
        }
    }
    if (id < 0) {
        lists_.emplace_back();
        id = static_cast<int>(lists_.size()) - 1;
    }

    DisplayList &list = lists_[id];
    list.address = address & 0x0FFFFFFFu;
    list.pc = list.address;
    list.stall = stall & 0x0FFFFFFCu;
    list.callbackId = callbackId;
    list.stack.clear();
    list.state = kGeListQueued;
    if (head) {
        currentList_ = id;
    } else {
        currentList_ = id;
    }

    // The engine runs the list until it reaches the stall address.
    runLists();
    return id;
}

bool GeContext::updateStall(int id, u32 stall) {
    DisplayList *list = findList(id);
    // If the requested list is not found or has already completed, but
    // there is a stalled list waiting for its stall address to be moved,
    // apply the update to that stalled list instead. This works around
    // games that pass the magic constant (kGeListIdMagic) instead of the
    // actual list ID returned by sceGeListEnQueue.
    if (list == nullptr || list->state == kGeListCompleted) {
        DisplayList *stalledList = nullptr;
        for (DisplayList &l : lists_) {
            if (l.state == kGeListStalled) {
                stalledList = &l;
                break;
            }
        }
        if (stalledList != nullptr) {
            list = stalledList;
        }
    }
    if (list == nullptr) {
        return false;
    }
    // The engine fetches whole words, so a stall address that is not
    // on a word boundary would never be reached.
    list->stall = stall & 0x0FFFFFFCu;
    runLists();
    return true;
}

u32 GeContext::listSyncState(int id) const {
    const DisplayList *list = findList(id);
    if (list == nullptr) {
        // The list has been freed, so it is over and done with.
        return kGeListStateCompleted;
    }
    switch (list->state) {
    case kGeListQueued:
        return kGeListStateQueued;
    case kGeListRunning:
    case kGeListStalled:
        return list->pc == list->stall ? kGeListStateStalling
                                       : kGeListStateDrawing;
    case kGeListCompleted:
        return kGeListStateCompleted;
    default:
        return kGeListStateCompleted;
    }
}

u32 GeContext::drawSyncState() const {
    // The engine works through the lists in the order they were queued.
    for (const DisplayList &list : lists_) {
        if (list.state == kGeListNone || list.state == kGeListCompleted) {
            continue;
        }
        if (list.state == kGeListQueued) {
            return kGeListStateQueued;
        }
        return list.pc == list.stall ? kGeListStateStalling
                                     : kGeListStateDrawing;
    }
    return kGeListStateCompleted;
}

u32 GeContext::stalledListCount() const {
    u32 count = 0;
    for (const DisplayList &list : lists_) {
        if (list.state == kGeListStalled) {
            ++count;
        }
    }
    return count;
}

void GeContext::completeList(int id) {
    DisplayList *list = findList(id);
    if (list == nullptr) {
        return;
    }
    // The list runs to its end, ignoring the stall address.
    GeListRunner runner(*this, memory_);
    bool stalled = false;
    runner.run(list->pc, 0, &list->stack, &stalled);
    list->pc = runner.lastPc();
    list->state = kGeListCompleted;
}

void GeContext::completeAllLists() {
    for (size_t index = 0; index < lists_.size(); ++index) {
        DisplayList &list = lists_[index];
        if (list.state == kGeListNone || list.state == kGeListCompleted) {
            continue;
        }
        // A list that is waiting at its stall address is waiting for
        // the game to fill it in, so it is left alone.
        if (list.state == kGeListStalled) {
            continue;
        }
        GeListRunner runner(*this, memory_);
        bool stalled = false;
        runner.run(list.pc, 0, &list.stack, &stalled);
        list.pc = runner.lastPc();
        list.state = kGeListCompleted;
    }
    // The lists that have finished are free for the next frame.
    for (DisplayList &list : lists_) {
        if (list.state == kGeListCompleted) {
            list.state = kGeListNone;
            list.stack.clear();
        }
    }
}

GeContext::DisplayList *GeContext::findList(int id) {
    if (id < 0 || static_cast<size_t>(id) >= lists_.size()) {
        return nullptr;
    }
    DisplayList &list = lists_[id];
    if (list.state == kGeListNone) {
        return nullptr;
    }
    return &list;
}

const GeContext::DisplayList *GeContext::findList(int id) const {
    if (id < 0 || static_cast<size_t>(id) >= lists_.size()) {
        return nullptr;
    }
    const DisplayList &list = lists_[id];
    if (list.state == kGeListNone) {
        return nullptr;
    }
    return &list;
}

void GeContext::runLists() {
    // The engine works through the lists in the order they were queued.
    for (size_t index = 0; index < lists_.size(); ++index) {
        DisplayList &list = lists_[index];
        if (list.state == kGeListNone || list.state == kGeListCompleted) {
            continue;
        }
        GeListRunner runner(*this, memory_);
        bool stalled = false;
        runner.run(list.pc, list.stall, &list.stack, &stalled);
        list.pc = runner.lastPc();
        if (stalled && !runner.ended()) {
            list.state = kGeListStalled;
            // The engine stops at the stall address until the game
            // moves it on.
            break;
        }
        list.state = kGeListCompleted;
    }
}

} // namespace psp
} // namespace gameport
