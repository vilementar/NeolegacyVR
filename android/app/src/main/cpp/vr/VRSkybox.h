// ==============================================================================
// VRSkybox.h - 360-degree Stereoscopic Minecraft Skybox / Cubemap Panorama
// Renders the authentic 6-face Minecraft title panorama around the player in VR
// ==============================================================================

#pragma once

#include "../stubs/AndroidMaths.h"
#include <GLES3/gl3.h>

class VRSkybox {
public:
    static VRSkybox& Instance() {
        static VRSkybox s_instance;
        return s_instance;
    }

    // Loads the 6 authentic panorama textures (panorama0..5.png) and builds geometry
    bool Initialize();

    // Renders a world-stationary skybox that follows head rotation only.
    void Render(const Matrix4& projection, const Matrix4& view);

    bool IsInitialized() const { return m_initialized; }

private:
    VRSkybox();
    ~VRSkybox();

    bool LoadFaceTexture(int faceIndex, const char* assetName);

    bool m_initialized;

    GLuint m_textures[6];
    GLuint m_vao;
    GLuint m_vbo;
    GLuint m_shaderProgram;
};
