#pragma once

#include <GLES3/gl3.h>
#include <dlfcn.h>
#include <android/log.h>

class RealGLES {
public:
    typedef void (*PFN_glBindTexture)(GLenum target, GLuint texture);
    typedef void (*PFN_glViewport)(GLint x, GLint y, GLsizei width, GLsizei height);
    typedef void (*PFN_glEnable)(GLenum cap);
    typedef void (*PFN_glDisable)(GLenum cap);
    typedef void (*PFN_glBlendFunc)(GLenum sfactor, GLenum dfactor);
    typedef void (*PFN_glClearColor)(GLfloat red, GLfloat green, GLfloat blue, GLfloat alpha);
    typedef void (*PFN_glClear)(GLbitfield mask);
    typedef void (*PFN_glDepthMask)(GLboolean flag);
    typedef void (*PFN_glDepthFunc)(GLenum func);
    typedef void (*PFN_glTexParameteri)(GLenum target, GLenum pname, GLint param);
    typedef void (*PFN_glActiveTexture)(GLenum texture);
    typedef void (*PFN_glGenTextures)(GLsizei n, GLuint* textures);
    typedef void (*PFN_glDeleteTextures)(GLsizei n, const GLuint* textures);
    typedef void (*PFN_glTexImage2D)(GLenum target, GLint level, GLint internalformat, GLsizei width, GLsizei height, GLint border, GLenum format, GLenum type, const void* pixels);
    typedef void (*PFN_glTexSubImage2D)(GLenum target, GLint level, GLint xoffset, GLint yoffset, GLsizei width, GLsizei height, GLenum format, GLenum type, const void* pixels);
    typedef void (*PFN_glLineWidth)(GLfloat width);
    typedef void (*PFN_glColorMask)(GLboolean red, GLboolean green, GLboolean blue, GLboolean alpha);
    typedef void (*PFN_glCullFace)(GLenum mode);
    typedef void (*PFN_glFrontFace)(GLenum mode);
    typedef void (*PFN_glStencilFunc)(GLenum func, GLint ref, GLuint mask);
    typedef void (*PFN_glStencilMask)(GLuint mask);
    typedef void (*PFN_glPolygonOffset)(GLfloat factor, GLfloat units);
    typedef void (*PFN_glBindFramebuffer)(GLenum target, GLuint framebuffer);
    typedef void (*PFN_glGenFramebuffers)(GLsizei n, GLuint* framebuffers);
    typedef void (*PFN_glFramebufferTexture2D)(GLenum target, GLenum attachment, GLenum textarget, GLuint texture, GLint level);
    typedef void (*PFN_glGenRenderbuffers)(GLsizei n, GLuint* renderbuffers);
    typedef void (*PFN_glBindRenderbuffer)(GLenum target, GLuint renderbuffer);
    typedef void (*PFN_glRenderbufferStorage)(GLenum target, GLenum internalformat, GLsizei width, GLsizei height);
    typedef void (*PFN_glFramebufferRenderbuffer)(GLenum target, GLenum attachment, GLenum renderbuffertarget, GLuint renderbuffer);
    typedef void (*PFN_glBindVertexArray)(GLuint array);
    typedef void (*PFN_glGenVertexArrays)(GLsizei n, GLuint* arrays);
    typedef void (*PFN_glBindBuffer)(GLenum target, GLuint buffer);
    typedef void (*PFN_glGenBuffers)(GLsizei n, GLuint* buffers);
    typedef void (*PFN_glBufferData)(GLenum target, GLsizeiptr size, const void* data, GLenum usage);
    typedef void (*PFN_glDrawArrays)(GLenum mode, GLint first, GLsizei count);
    typedef void (*PFN_glUseProgram)(GLuint program);
    typedef void (*PFN_glUniformMatrix4fv)(GLint location, GLsizei count, GLboolean transpose, const GLfloat* value);
    typedef void (*PFN_glUniform1i)(GLint location, GLint v0);
    typedef GLint (*PFN_glGetUniformLocation)(GLuint program, const GLchar* name);

    static inline PFN_glBindTexture BindTexture = nullptr;
    static inline PFN_glViewport Viewport = nullptr;
    static inline PFN_glEnable Enable = nullptr;
    static inline PFN_glDisable Disable = nullptr;
    static inline PFN_glBlendFunc BlendFunc = nullptr;
    static inline PFN_glClearColor ClearColor = nullptr;
    static inline PFN_glClear Clear = nullptr;
    static inline PFN_glDepthMask DepthMask = nullptr;
    static inline PFN_glDepthFunc DepthFunc = nullptr;
    static inline PFN_glTexParameteri TexParam = nullptr;
    static inline PFN_glActiveTexture ActiveTexture = nullptr;
    static inline PFN_glGenTextures GenTextures = nullptr;
    static inline PFN_glDeleteTextures DeleteTextures = nullptr;
    static inline PFN_glTexImage2D TexImage2D = nullptr;
    static inline PFN_glTexSubImage2D TexSubImage2D = nullptr;
    static inline PFN_glLineWidth LineWidth = nullptr;
    static inline PFN_glColorMask ColorMask = nullptr;
    static inline PFN_glCullFace CullFace = nullptr;
    static inline PFN_glFrontFace FrontFace = nullptr;
    static inline PFN_glStencilFunc StencilFunc = nullptr;
    static inline PFN_glStencilMask StencilMask = nullptr;
    static inline PFN_glPolygonOffset PolygonOffset = nullptr;
    static inline PFN_glBindFramebuffer BindFramebuffer = nullptr;
    static inline PFN_glGenFramebuffers GenFramebuffers = nullptr;
    static inline PFN_glFramebufferTexture2D FramebufferTexture2D = nullptr;
    static inline PFN_glGenRenderbuffers GenRenderbuffers = nullptr;
    static inline PFN_glBindRenderbuffer BindRenderbuffer = nullptr;
    static inline PFN_glRenderbufferStorage RenderbufferStorage = nullptr;
    static inline PFN_glFramebufferRenderbuffer FramebufferRenderbuffer = nullptr;
    static inline PFN_glBindVertexArray BindVertexArray = nullptr;
    static inline PFN_glGenVertexArrays GenVertexArrays = nullptr;
    static inline PFN_glBindBuffer BindBuffer = nullptr;
    static inline PFN_glGenBuffers GenBuffers = nullptr;
    static inline PFN_glBufferData BufferData = nullptr;
    static inline PFN_glDrawArrays DrawArrays = nullptr;
    static inline PFN_glUseProgram UseProgram = nullptr;
    static inline PFN_glUniformMatrix4fv UniformMatrix4fv = nullptr;
    static inline PFN_glUniform1i Uniform1i = nullptr;
    static inline PFN_glGetUniformLocation GetUniformLocation = nullptr;

    static void Init() {
        static bool s_inited = false;
        if (s_inited) return;

        void* handle = dlopen("libGLESv3.so", RTLD_NOW | RTLD_GLOBAL);
        if (!handle) handle = dlopen("libGLESv2.so", RTLD_NOW | RTLD_GLOBAL);
        if (!handle) {
            __android_log_print(ANDROID_LOG_ERROR, "MinecraftVR_4J", "Failed to dlopen libGLESv3.so!");
            return;
        }

        BindTexture = (PFN_glBindTexture)dlsym(handle, "glBindTexture");
        Viewport = (PFN_glViewport)dlsym(handle, "glViewport");
        Enable = (PFN_glEnable)dlsym(handle, "glEnable");
        Disable = (PFN_glDisable)dlsym(handle, "glDisable");
        BlendFunc = (PFN_glBlendFunc)dlsym(handle, "glBlendFunc");
        ClearColor = (PFN_glClearColor)dlsym(handle, "glClearColor");
        Clear = (PFN_glClear)dlsym(handle, "glClear");
        DepthMask = (PFN_glDepthMask)dlsym(handle, "glDepthMask");
        DepthFunc = (PFN_glDepthFunc)dlsym(handle, "glDepthFunc");
        TexParam = (PFN_glTexParameteri)dlsym(handle, "glTexParameteri");
        ActiveTexture = (PFN_glActiveTexture)dlsym(handle, "glActiveTexture");
        GenTextures = (PFN_glGenTextures)dlsym(handle, "glGenTextures");
        DeleteTextures = (PFN_glDeleteTextures)dlsym(handle, "glDeleteTextures");
        TexImage2D = (PFN_glTexImage2D)dlsym(handle, "glTexImage2D");
        TexSubImage2D = (PFN_glTexSubImage2D)dlsym(handle, "glTexSubImage2D");
        LineWidth = (PFN_glLineWidth)dlsym(handle, "glLineWidth");
        ColorMask = (PFN_glColorMask)dlsym(handle, "glColorMask");
        CullFace = (PFN_glCullFace)dlsym(handle, "glCullFace");
        FrontFace = (PFN_glFrontFace)dlsym(handle, "glFrontFace");
        StencilFunc = (PFN_glStencilFunc)dlsym(handle, "glStencilFunc");
        StencilMask = (PFN_glStencilMask)dlsym(handle, "glStencilMask");
        PolygonOffset = (PFN_glPolygonOffset)dlsym(handle, "glPolygonOffset");
        BindFramebuffer = (PFN_glBindFramebuffer)dlsym(handle, "glBindFramebuffer");
        GenFramebuffers = (PFN_glGenFramebuffers)dlsym(handle, "glGenFramebuffers");
        FramebufferTexture2D = (PFN_glFramebufferTexture2D)dlsym(handle, "glFramebufferTexture2D");
        GenRenderbuffers = (PFN_glGenRenderbuffers)dlsym(handle, "glGenRenderbuffers");
        BindRenderbuffer = (PFN_glBindRenderbuffer)dlsym(handle, "glBindRenderbuffer");
        RenderbufferStorage = (PFN_glRenderbufferStorage)dlsym(handle, "glRenderbufferStorage");
        FramebufferRenderbuffer = (PFN_glFramebufferRenderbuffer)dlsym(handle, "glFramebufferRenderbuffer");
        BindVertexArray = (PFN_glBindVertexArray)dlsym(handle, "glBindVertexArray");
        GenVertexArrays = (PFN_glGenVertexArrays)dlsym(handle, "glGenVertexArrays");
        BindBuffer = (PFN_glBindBuffer)dlsym(handle, "glBindBuffer");
        GenBuffers = (PFN_glGenBuffers)dlsym(handle, "glGenBuffers");
        BufferData = (PFN_glBufferData)dlsym(handle, "glBufferData");
        DrawArrays = (PFN_glDrawArrays)dlsym(handle, "glDrawArrays");
        UseProgram = (PFN_glUseProgram)dlsym(handle, "glUseProgram");
        UniformMatrix4fv = (PFN_glUniformMatrix4fv)dlsym(handle, "glUniformMatrix4fv");
        Uniform1i = (PFN_glUniform1i)dlsym(handle, "glUniform1i");
        GetUniformLocation = (PFN_glGetUniformLocation)dlsym(handle, "glGetUniformLocation");

        s_inited = true;
        __android_log_print(ANDROID_LOG_INFO, "MinecraftVR_4J", "RealGLES dispatch table initialized successfully.");
    }
};
