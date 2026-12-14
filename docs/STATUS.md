# GamePort Status

## Render Path Instrumentation (2026-12-14)

### On-Device State
- App shows overlay: "running / frames: 3170" (guest is executing)
- Screen is BLACK except one small gold textured sliver in the bottom-right corner
- Therefore: guest CPU, HLE, GE command processing and GL all function; the produced frame is essentially empty or read from the wrong location

### What is PROVEN Working vs Unproven
| Component | Status | Evidence |
|-----------|--------|----------|
| Guest CPU (MIPS) | ✅ Working | Instructions executing, frame count increments |
| HLE (syscalls, modules) | ✅ Working | Game boots, APIs respond |
| GE command submission | ✅ Working | `commandCount()` increments, draw calls happen |
| GL/Renderer pipeline | ✅ Working | Placeholder gradient + triangle renders when no guest frame |
| **Framebuffer readback** | ❌ **Unproven** | Black screen with one gold sliver suggests wrong buffer/stride/address |

### Exact Call Chain (with silent-failure early returns)

```
native_main.cpp:381-384 (Engine::render)
    └─ runtime_.readFramebuffer(&pixels)
        └─ game_runtime.cpp:121-126 (GameRuntime::readFramebuffer)
            └─ ge_.readDisplayFramebuffer(out)
                └─ ge.cpp:435-508 (GeContext::readDisplayFramebuffer)
                    ├─ Uses displayWidth_/displayHeight_ (defaults 480x272)
                    ├─ Prefers RENDER framebuffer (framebufferAddress_/framebufferWidth_) over DISPLAY framebuffer
                    ├─ Falls back to DISPLAY framebuffer if render address/stride is 0
                    ├─ Early returns (SILENT):
                    │   ├─ Line 442-444: if (width == 0 || height == 0) return;
                    │   ├─ Line 455-459: if (address == 0 || stride == 0) fall back to display*
                    │   └─ Line 460-462: if (address == 0 || stride == 0) return;
                    └─ Converts guest VRAM (565/5551/4444/8888) → RGBA8888

native_main.cpp:383-384 (Engine::render)
    └─ renderer_.setGuestFramebuffer(pixels, runtime_.displayWidth(), runtime_.displayHeight())
        └─ core/renderer.cpp:213-235 (Renderer::setGuestFramebuffer)
            ├─ Line 215-217: if (width == 0 || height == 0 || guestTexture_ == 0) return;  // SILENT
            ├─ Line 218-221: if (pixels.size() < width*height*4) return;  // SILENT
            └─ Uploads to GL texture
```

### Key Suspects (from code review)
1. **`displayStride_` defaults to 0** (ge.h:300) — only set by `sceDisplaySetFrameBuf` HLE call
2. **Readback prefers RENDER framebuffer** (ge.cpp:452-453) — may read from wrong buffer in double-buffered setup
3. **Silent early returns** in both `readDisplayFramebuffer` and `setGuestFramebuffer` — failures are invisible
4. **Stride handling when 0** — falls back but may still be 0 if game never called `sceDisplaySetFrameBuf`

### New Diagnostics (counters added)
| Counter | Purpose | Distinguishes |
|---------|---------|---------------|
| `guestBlitAttempts_` | Every call to `setGuestFramebuffer` | (i) blit never attempted |
| `guestBlitSuccess_` | Blit accepted (texture uploaded) | (ii) blit rejected for short buffer / zero dims |
| `guestBlitRejected_` | Blit rejected (early return) | (iii) blit succeeding but guest buffer mostly black |
| `lastBlitReason_` + payload | Which early-return branch fired + sizes | (iv) wrong stride/duplicate read |
| `displayWidth/Height/Stride` getters | What the GE thinks the display is | Confirms GE registers vs defaults |
| `geDrawCallsThisFrame` / `commandCount` | GE activity per frame | Correlates draw activity with blit |

### Overlay Format (2-3 lines, 11sp monospace)
```
running
frames: N  ge: C
blit: ok/an  guest: WxH px:B  disp: WxH stride:S  why: <reason>
```
- `blit: ok` = success, `an` = attempted but rejected (rejected count > 0)
- `guest: WxH` = width/height passed to `setGuestFramebuffer`
- `px:B` = `pixels.size()` bytes actually provided
- `disp: WxH stride:S` = GE's `displayWidth_`, `displayHeight_`, `displayStride_`
- `why: <reason>` = reject reason truncated to 24 chars (e.g., "zero-dim", "short-buffer", "no-tex")

### Shortest Path for Human to Read Numbers
Watch the on-screen overlay — the second line now shows blit health and the third line shows the exact sizes/strides the readback path is using. If `blit: an` and `why: short-buffer`, the guest provided fewer bytes than `width*height*4`. If `blit: ok` but screen is black, the buffer contains mostly zeros (wrong address/stride). If `disp: 480x272 stride:0`, the game never set the display framebuffer via `sceDisplaySetFrameBuf`.
