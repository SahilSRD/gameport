// ge.h - the PSP's geometry engine.
//
// The game never draws anything itself: it builds a display list of
// command words and hands it to the geometry engine, which turns the
// list into pixels in the video RAM. The port keeps the same split: the
// list is interpreted here and the pixels end up in the VRAM, in the
// format and at the address the game asked for.
//
// The command words are the PSP's own:
//   bits 31 to 24   the command number
//   bits 23 to 0    the command's data
// Every word in a display list is a command. There are no separate data
// words: the commands that carry a matrix or a light load their data
// with a run of commands that follow them.
//
// The reference for the decoding is PPSSPP's GPU directory, which
// follows the same hardware the game was written against.

#ifndef GAMEPORT_PSP_GE_H
#define GAMEPORT_PSP_GE_H

#include <vector>

#include "psp/memory.h"
#include "psp/types.h"

namespace gameport {
namespace psp {

// The helper that runs a display list. It is declared here so that it
// can reach the engine's registers.
class GeListRunner;

// The buffer formats the engine can draw into and read textures from.
enum GeFormat : u32 {
    kGeFormat565 = 0,
    kGeFormat5551 = 1,
    kGeFormat4444 = 2,
    kGeFormat8888 = 3,
    kGeFormatClut4 = 4,
    kGeFormatClut8 = 5,
    kGeFormatClut16 = 6,
    kGeFormatClut32 = 7,
};

// The geometry engine.
class GeContext {
  public:
    explicit GeContext(Memory &memory);

    // Puts the engine back into its power-on state.
    void reset();

    // The states a display list can be in. The names are the ones the
    // firmware uses.
    enum GeListState : u32 {
        kGeListNone = 0,
        kGeListQueued,
        kGeListRunning,
        kGeListStalled,
        kGeListCompleted,
    };

    // The states the firmware reports for the engine, in the terms
    // sceGeListSync and sceGeDrawSync use.
    enum GeEngineState : u32 {
        kGeListStateCompleted = 0,
        kGeListStateQueued = 1,
        kGeListStateDrawing = 2,
        kGeListStateStalling = 3,
    };

    // Puts a display list in the engine's queue and runs it as far as
    // the stall address lets it. The engine stops when it reaches the
    // stall address, so a list the game fills in after it queued it
    // waits there until the game moves the stall address on.
    // The number of the list is returned.
    // When `head` is set the list goes to the front of the queue.
    int enqueueList(u32 address, u32 stall, u32 callbackId, u32 optParamAddr,
                    bool head = false);

    // Moves the stall address of a list and lets the engine run on from
    // there. Returns false when there is no such list.
    bool updateStall(int id, u32 stall);

    // The state of a list, in the terms the firmware uses: 0 finished,
    // 1 waiting, 2 drawing, 3 waiting at its stall address.
    u32 listSyncState(int id) const;

    // The state of the engine as a whole, in the same terms.
    u32 drawSyncState() const;

    // Whether the engine is in clear mode. In clear mode a draw does
    // not texture or blend: it writes the colour of the first vertex
    // into the channels the clear mode names.
    bool clearModeOn() const { return (clearMode_ & 1) != 0; }

    // The number of the list the engine is working on.
    int currentList() const { return currentList_; }

    // Runs a list to its end, ignoring the stall address.
    void completeList(int id);

    // Runs every list in the queue to its end and frees the ones that
    // have finished.
    void completeAllLists();

    // Runs the display list that starts at `address` and returns when
    // the list ends. The list may jump around and call itself.
    void runList(u32 address);

    // The framebuffer the display shows, as the game set it with
    // sceDisplaySetFrameBuf.
    void setDisplayFramebuffer(u32 address, u32 stride, u32 format);
    u32 displayFramebuffer() const { return displayFramebuffer_; }
    u32 displayFramebufferStride() const { return displayStride_; }
    u32 displayFramebufferFormat() const { return displayFormat_; }
    u32 displaySetFrameBufCalls() const { return displaySetFrameBufCalls_; }

    // The buffer the engine's own FRAMEBUFPTR command points at, which is
    // where the draws actually land.
    u32 renderFramebuffer() const { return framebufferAddress_; }
    u32 renderFramebufferStride() const { return framebufferWidth_; }
    u32 renderFramebufferFormat() const { return framebufferFormat_; }

    // The size of the display in pixels, as the game set it with
    // sceDisplaySetMode.
    void setDisplaySize(u32 width, u32 height);
    u32 displayWidth() const { return displayWidth_; }
    u32 displayHeight() const { return displayHeight_; }
    u32 displaySetModeCalls() const { return displaySetModeCalls_; }

    // Copies the display framebuffer into an RGBA buffer, one row after
    // the other. The buffer is resized to four bytes per pixel.
    void readDisplayFramebuffer(std::vector<u8> *out) const;

    // Diagnostics from the most recent framebuffer read.
    u32 lastNonBlackPixels() const { return lastNonBlackPixels_; }
    u32 lastTotalPixels() const { return lastTotalPixels_; }
    u32 lastDisplayNonBlackPixels() const { return lastDisplayNonBlackPixels_; }
    u32 lastRenderNonBlackPixels() const { return lastRenderNonBlackPixels_; }
    // 0 = none, 1 = display framebuffer, 2 = GE render target fallback.
    u32 lastReadSource() const { return lastReadSource_; }
    bool lastReadHadAddress() const { return lastReadHadAddress_; }
    bool lastReadHadStride() const { return lastReadHadStride_; }
    u32 stalledListCount() const;

    // Turns the pixel work of the rasteriser off. The display lists still
    // run and the draws are still counted, which lets a long run reach
    // the frames that matter without paying for the pixels of the frames
    // before them.
    void setRasterisationEnabled(bool enabled) { rasterise_ = enabled; }
    bool rasterisationEnabled() const { return rasterise_; }

    // The number of commands and of primitives the engine has run.
    u64 commandCount() const { return commandCount_; }
    u64 drawCount() const { return drawCount_; }

    // The number of commands the engine did not understand.
    u64 unknownCount() const { return unknownCount_; }

    // The number of commands the engine knows about but does not act
    // on, such as the lights and the materials.
    u64 ignoredCount() const { return ignoredCount_; }

    // The number of pixels the engine has written into the frame
    // buffer, and the number of triangles it threw away because they
    // faced away from the camera.
    u64 pixelCount() const { return pixelCount_; }
    u64 culledCount() const { return culledCount_; }
    u64 brightPixelCount() const { return brightPixelCount_; }

    // True when normal-mode drawing has happened since the last clear.
    // Used to prevent clear-mode strips drawn after scene content from
    // wiping the framebuffer.
    bool normalDrawnSinceLastClear_ = false;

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
    };

    // One level of the texture unit.
    struct Texture {
        // The address the command carried. The top four bits of the
        // address the engine uses come from the buffer width, so both
        // values are kept as the commands gave them.
        u32 address = 0;
        // The width and the height of the texture, in texels.
        u32 width = 0;
        u32 height = 0;
        // The number of texels in a row of the texture's memory. A
        // texture can be wider than the image it holds. The command
        // carries more than just the width: the top bits of it are the
        // top bits of the texture's address.
        u32 bufferWidth = 0;
        u32 format = kGeFormat565;
        u32 mapMode = 0;
        u32 filter = 0;
        u32 wrap = 0;
        u32 level = 0;
        u32 function = 0;
        u32 environmentColor = 0;
    };

    // One display list in the engine's queue.
    struct DisplayList {
        // Where the list starts.
        u32 address = 0;
        // Where the engine has got to in the list.
        u32 pc = 0;
        // The address the engine stops at.
        u32 stall = 0;
        u32 state = kGeListNone;
        u32 callbackId = 0;
        // The stack the CALL and RET commands use.
        std::vector<u32> stack;
    };

    // The engine's registers.
    u32 framebufferAddress_ = 0;
    u32 framebufferWidth_ = 0;
    u32 framebufferFormat_ = kGeFormat8888;
    u32 zbufferAddress_ = 0;
    u32 zbufferWidth_ = 0;

    float viewportXScale_ = 0.0f;
    float viewportYScale_ = 0.0f;
    float viewportZScale_ = 0.0f;
    float viewportXCenter_ = 0.0f;
    float viewportYCenter_ = 0.0f;
    float viewportZCenter_ = 0.0f;
    float offsetX_ = 0.0f;
    float offsetY_ = 0.0f;
    // The scale and the offset the texture unit puts on the texture
    // coordinates.
    float textureScaleU_ = 1.0f;
    float textureScaleV_ = 1.0f;
    float textureOffsetU_ = 0.0f;
    float textureOffsetV_ = 0.0f;

    u32 scissorX1_ = 0;
    u32 scissorY1_ = 0;
    u32 scissorX2_ = 0x3FF;
    u32 scissorY2_ = 0x3FF;
    // The region the engine culls against. It has the same layout as
    // the scissor but is a different register.
    u32 regionX1_ = 0;
    u32 regionY1_ = 0;
    u32 regionX2_ = 0x3FF;
    u32 regionY2_ = 0x3FF;

    u32 base_ = 0;
    u32 offsetAddress_ = 0;
    u32 originAddress_ = 0;

    u32 vertexType_ = 0;
    u32 vertexAddress_ = 0;
    u32 indexAddress_ = 0;

    u32 clearMode_ = 0;
    u32 alphaTest_ = 0;
    u32 zTest_ = 0;
    u32 blendMode_ = 0;
    u32 blendFixedA_ = 0;
    u32 blendFixedB_ = 0;
    u32 shadeMode_ = 1;
    u32 cull_ = 0;

    bool alphaBlendEnabled_ = false;
    bool alphaTestEnabled_ = false;
    bool zTestEnabled_ = false;
    bool cullFaceEnabled_ = false;
    bool depthClipEnabled_ = false;
    bool textureEnabled_ = false;
    bool ditherEnabled_ = false;

    float worldMatrix_[12] = {};
    float viewMatrix_[12] = {};
    // The projection matrix is a full four by four matrix.
    float projectionMatrix_[16] = {};
    float textureMatrix_[12] = {};

    Texture textures_[8];
    u32 clutAddress_ = 0;
    u32 clutAddressUpper_ = 0;
    // The layout of the colour lookup table: 0 is BGR 5650, 1 is ABGR
    // 1555, 2 is ABGR 4444 and 3 is ABGR 8888.
    u32 clutFormat_ = 3;
    // Whether the lights change the colour of the surfaces.
    bool lightingEnabled_ = false;
    // The colours of the material. The bytes of the colour commands
    // are red, green and blue, in that order.
    u32 materialEmissive_ = 0;
    u32 materialAmbient_ = 0;
    u32 materialDiffuse_ = 0;
    u32 materialSpecular_ = 0;
    u32 materialAlpha_ = 0;
    // The colour the lights add to every surface.
    u32 ambientColor_ = 0;
    u32 ambientAlpha_ = 0;

    u32 displayFramebuffer_ = 0;
    u32 displayStride_ = 0;
    u32 displayFormat_ = kGeFormat8888;
    bool rasterise_ = true;
    u32 displayWidth_ = 480;
    u32 displayHeight_ = 272;

    mutable u32 lastNonBlackPixels_ = 0;
    mutable u32 lastTotalPixels_ = 0;
    mutable u32 lastDisplayNonBlackPixels_ = 0;
    mutable u32 lastRenderNonBlackPixels_ = 0;
    mutable u32 lastReadSource_ = 0;
    mutable bool lastReadHadAddress_ = false;
    mutable bool lastReadHadStride_ = false;
    mutable u32 displaySetFrameBufCalls_ = 0;
    mutable u32 displaySetModeCalls_ = 0;

    Memory &memory_;
    u64 commandCount_ = 0;
    u64 drawCount_ = 0;
    u64 unknownCount_ = 0;
    u64 ignoredCount_ = 0;
    u64 pixelCount_ = 0;
    u64 culledCount_ = 0;
    u64 brightPixelCount_ = 0;

    // The lists the engine is working through.
    std::vector<DisplayList> lists_;
    // The list the engine is running.
    int currentList_ = -1;

    // Finds a list by its number. A list that has finished and been
    // freed is not found.
    DisplayList *findList(int id);
    const DisplayList *findList(int id) const;

    // Runs the lists in the queue, in the order they were queued.
    void runLists();

    // The helper that runs the lists needs the registers above.
    friend class GeListRunner;
};

} // namespace psp
} // namespace gameport

#endif // GAMEPORT_PSP_GE_H
