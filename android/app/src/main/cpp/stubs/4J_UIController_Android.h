#pragma once

#include "IggyStubs.h"
#include "Common/UI/UIController.h"
#include "gdraw_gl.h"

class ConsoleUIController : public UIController
{
public:
    void init(S32 w, S32 h) {
        preInit(w, h);
        postInit();
    }

    void render();

    void shutdown() {}
    void beginIggyCustomDraw4J(IggyCustomDrawCallbackRegion *region, CustomDrawData *customDrawRegion) {
        if (region && customDrawRegion) {
            gdraw_GL_BeginCustomDraw_4J(region, customDrawRegion->mat);
        }
    }
    virtual CustomDrawData *setupCustomDraw(UIScene *scene, IggyCustomDrawCallbackRegion *region) {
        CustomDrawData *customDrawRegion = new CustomDrawData();
        memset(customDrawRegion, 0, sizeof(CustomDrawData));
        if (region) {
            float sw = (getScreenWidth() > 0.0f) ? getScreenWidth() : 1920.0f;
            float sh = (getScreenHeight() > 0.0f) ? getScreenHeight() : 1080.0f;
            float rw = region->x1 - region->x0;
            float rh = region->y1 - region->y0;
            // Origin (0,0) in region-local space maps to (region->x0, region->y0) on screen.
            customDrawRegion->x0 = 0.0f;
            customDrawRegion->y0 = 0.0f;
            customDrawRegion->x1 = rw;
            customDrawRegion->y1 = rh;
            customDrawRegion->mat[0] = 2.0f / sw;
            customDrawRegion->mat[5] = -2.0f / sh;
            customDrawRegion->mat[3] = -1.0f + 2.0f * (region->x0 / sw);
            customDrawRegion->mat[7] =  1.0f - 2.0f * (region->y0 / sh);
            customDrawRegion->mat[10] = 1.0f;
            customDrawRegion->mat[15] = 1.0f;
        }
        if (region) {
            gdraw_GL_BeginCustomDraw_4J(region, customDrawRegion->mat);
        }
        setupCustomDrawGameStateAndMatrices(scene, customDrawRegion);
        return customDrawRegion;
    }
    virtual CustomDrawData *calculateCustomDraw(IggyCustomDrawCallbackRegion *region) {
        CustomDrawData *customDrawRegion = new CustomDrawData();
        memset(customDrawRegion, 0, sizeof(CustomDrawData));
        if (region) {
            float sw = (getScreenWidth() > 0.0f) ? getScreenWidth() : 1920.0f;
            float sh = (getScreenHeight() > 0.0f) ? getScreenHeight() : 1080.0f;
            float rw = region->x1 - region->x0;
            float rh = region->y1 - region->y0;
            customDrawRegion->x0 = 0.0f;
            customDrawRegion->y0 = 0.0f;
            customDrawRegion->x1 = rw;
            customDrawRegion->y1 = rh;
            customDrawRegion->mat[0] = 2.0f / sw;
            customDrawRegion->mat[5] = -2.0f / sh;
            customDrawRegion->mat[3] = -1.0f + 2.0f * (region->x0 / sw);
            customDrawRegion->mat[7] =  1.0f - 2.0f * (region->y0 / sh);
            customDrawRegion->mat[10] = 1.0f;
            customDrawRegion->mat[15] = 1.0f;
        }
        return customDrawRegion;
    }
    virtual void endCustomDraw(IggyCustomDrawCallbackRegion *region) {
        endCustomDrawGameStateAndMatrices();
        if (region) {
            gdraw_GL_EndCustomDraw(region);
        }
    }

protected:
    virtual void setTileOrigin(S32 xPos, S32 yPos) {}

public:
    // Wrap only a texture that is still owned by C4JRender and is a live GL object in
    // the current GLES context. Texture ids can outlive their backing object in the
    // engine's memory-texture LRU, so blindly wrapping the integer here can hand GFx an
    // invalid Adreno texture (the crash this path used to avoid).
    GDrawTexture *getSubstitutionTexture(int textureId) {
        if (textureId <= 0) return nullptr;

        void *textureHandle = RenderManager.TextureGetTexture(textureId);
        if (!textureHandle) return nullptr;
        const GLuint texture = static_cast<GLuint>(reinterpret_cast<uintptr_t>(textureHandle));
        if (texture == 0 || glIsTexture(texture) != GL_TRUE) return nullptr;

        // Query the dimensions on unit 0, restoring all touched texture state exactly.
        // gdraw_GL_WrappedTextureCreate also saves/restores its binding, but doing this
        // validation first prevents creation of a wrapper for a zero-sized/stale object.
        GLint previousActive = GL_TEXTURE0;
        GLint previousBinding = 0;
        GLint width = 0;
        GLint height = 0;
        RealGLES::Init();
        glGetIntegerv(GL_ACTIVE_TEXTURE, &previousActive);
        RealGLES::ActiveTexture(GL_TEXTURE0);
        glGetIntegerv(GL_TEXTURE_BINDING_2D, &previousBinding);
        RealGLES::BindTexture(GL_TEXTURE_2D, texture);
        glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_WIDTH, &width);
        glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_HEIGHT, &height);
        RealGLES::BindTexture(GL_TEXTURE_2D, static_cast<GLuint>(previousBinding));
        RealGLES::ActiveTexture(static_cast<GLenum>(previousActive));

        if (width <= 0 || height <= 0 || width > 16384 || height > 16384) return nullptr;
        return gdraw_GL_WrappedTextureCreate(static_cast<S32>(texture), width, height, 0);
    }

    // gdraw's wrapper is user-owned: releasing it frees only the gdraw handle, not the
    // GL texture, which remains owned by Minecraft::textures / C4JRender.
    void destroySubstitutionTexture(void *, GDrawTexture *texture) {
        if (texture) gdraw_GL_WrappedTextureDestroy(texture);
    }

    static void handleUnlockFullVersionCallback() {}
};

extern ConsoleUIController ui;
