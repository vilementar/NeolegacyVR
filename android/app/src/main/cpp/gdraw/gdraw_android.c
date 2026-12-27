// gdraw_android.c — Android GLES3 port of portable-lce gdraw
// Key difference from desktop gdraw.c:
// - GLES3 functions are directly linked (no SDL_GL_GetProcAddress / GLEW)
// - Don't redeclare gl* function pointer variables (GLES3 already declares them)
// - Use "#version 300 es" with precision qualifiers instead of "#version 330 core"
// - restoreFixedFunctionStateAfterIggy() is a no-op (fixed-function GL doesn't exist in GLES3)

#define GDRAW_ASSERTS

#include <GLES3/gl3.h>
#include <EGL/egl.h>
#include <android/log.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>

// Include our headers (flat layout — all in the same gdraw/ directory)
#include "gdraw.h"
#include "iggy.h"
#include "rrCore.h"

#define LOG_TAG "GDraw"

// gdraw_gl_resourcetype — defined in the portable-lce gdraw/ wrapper header
typedef enum gdraw_gl_resourcetype {
    GDRAW_GL_RESOURCE_rendertarget,
    GDRAW_GL_RESOURCE_texture,
    GDRAW_GL_RESOURCE_vertexbuffer,
    GDRAW_GL_RESOURCE__count,
} gdraw_gl_resourcetype;

// Legacy type alias needed by gdraw_gl_shared.inl
typedef GLuint GLhandle;
typedef gdraw_gl_resourcetype gdraw_resourcetype;
#define GDrawGLProgram GLuint

// ---- Shared .inl path setup ------------------------------------------------
#define gdraw_GLx_(id) gdraw_GL_##id
#define GDRAW_GLx_(id) GDRAW_GL_##id
#define GDRAW_SHADERS "gdraw_gl_shaders.inl"

// ---- Android: no function pointer loading needed ---------------------------
// GLES3 functions are directly available as linked symbols.
// We only need raw pointers saved for our compatibility hooks.

typedef void (*gdraw_vtxattrib_fn)(GLuint, GLint, GLenum, GLboolean, GLsizei, const void*);
typedef void (*gdraw_drawelements_fn)(GLenum, GLsizei, GLenum, const void*);
typedef GLuint (*gdraw_createshader_fn)(GLenum);
typedef void (*gdraw_shadersource_fn)(GLuint, GLsizei, const GLchar**, const GLint*);
typedef void (*gdraw_compileshader_fn)(GLuint);
typedef void (*gdraw_linkprogram_fn)(GLuint);
typedef void (*gdraw_useprogram_fn)(GLuint);
typedef void (*gdraw_teximage2d_fn)(GLenum, GLint, GLint, GLsizei, GLsizei, GLint, GLenum, GLenum, const void*);
typedef void (*gdraw_texsubimage2d_fn)(GLenum, GLint, GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, const void*);

static gdraw_vtxattrib_fn    gdraw_real_vtxattrib     = NULL;
static gdraw_drawelements_fn gdraw_real_drawelements  = NULL;
static gdraw_createshader_fn gdraw_real_createshader  = NULL;
static gdraw_shadersource_fn gdraw_real_shadersource  = NULL;
static gdraw_compileshader_fn gdraw_real_compileshader= NULL;
static gdraw_linkprogram_fn  gdraw_real_linkprogram   = NULL;
static gdraw_useprogram_fn   gdraw_real_useprogram    = NULL;
static gdraw_teximage2d_fn   gdraw_real_teximage2d    = NULL;
static gdraw_texsubimage2d_fn gdraw_real_texsubimage2d= NULL;

static GLuint gdraw_vao = 0;
static GLuint gdraw_screenvbo = 0;
static const void* gdraw_screenvbo_base = NULL;
static size_t gdraw_expected_vbo_size = 0;
static GLuint gdraw_screenibo = 0;
static GLuint gdraw_null_program = 0;

static void load_extensions(void) {
    // GLES3 functions are directly linked — just save raw pointers for hooks
    gdraw_real_vtxattrib     = (gdraw_vtxattrib_fn)eglGetProcAddress("glVertexAttribPointer");
    gdraw_real_drawelements  = (gdraw_drawelements_fn)eglGetProcAddress("glDrawElements");
    gdraw_real_createshader  = (gdraw_createshader_fn)eglGetProcAddress("glCreateShader");
    gdraw_real_shadersource  = (gdraw_shadersource_fn)eglGetProcAddress("glShaderSource");
    gdraw_real_compileshader = (gdraw_compileshader_fn)eglGetProcAddress("glCompileShader");
    gdraw_real_linkprogram   = (gdraw_linkprogram_fn)eglGetProcAddress("glLinkProgram");
    gdraw_real_useprogram    = (gdraw_useprogram_fn)eglGetProcAddress("glUseProgram");
    gdraw_real_teximage2d    = (gdraw_teximage2d_fn)eglGetProcAddress("glTexImage2D");
    gdraw_real_texsubimage2d = (gdraw_texsubimage2d_fn)eglGetProcAddress("glTexSubImage2D");

    // VAO is core in GLES3 — use directly
    if (gdraw_vao == 0) {
        glGenVertexArrays(1, &gdraw_vao);
        glBindVertexArray(gdraw_vao);
    }
}

static void clear_renderstate_platform_specific(void) {
    if (gdraw_vao) glBindVertexArray(gdraw_vao);
}

static void error_msg_platform_specific(const char* msg) {
    __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, "[GDraw] %s", msg);
}

#define GDRAW_PLATFORM_REPORT_GL_SITE(site) \
    do { if (site) __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, "[GDraw GL err] %s", (site)); } while(0)

#define GDRAW_MULTISAMPLING

#ifdef RR_BREAK
#undef RR_BREAK
#endif
#define RR_BREAK() \
    __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, "[GDraw] assert at %s:%d", __FILE__, __LINE__)

// ---- Shader type tracking ---------------------------------------------------
#define GDRAW_MAX_SHADERS 64
static struct { GLuint handle; GLenum type; } gdraw_shader_types[GDRAW_MAX_SHADERS];
static int gdraw_shader_type_count = 0;

static GLenum gdraw_get_shader_type(GLuint shader) {
    for (int i = 0; i < gdraw_shader_type_count; i++)
        if (gdraw_shader_types[i].handle == shader)
            return gdraw_shader_types[i].type;
    return GL_FRAGMENT_SHADER;
}

static GLuint gdraw_CreateShaderTracked(GLenum type) {
    GLuint h = gdraw_real_createshader(type);
    if (h && gdraw_shader_type_count < GDRAW_MAX_SHADERS) {
        gdraw_shader_types[gdraw_shader_type_count].handle = h;
        gdraw_shader_types[gdraw_shader_type_count].type   = type;
        gdraw_shader_type_count++;
    }
    return h;
}

static void gdraw_CompileShaderAndLog(GLuint shader) {
    gdraw_real_compileshader(shader);
    GLint status = 0;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &status);
    if (!status) {
        char log[2048] = {0}; GLint len = 0;
        glGetShaderInfoLog(shader, (GLsizei)sizeof(log)-1, &len, log);
        __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, "[GDraw GLSL] compile FAILED shader=%u:\n%s", shader, log);
    }
}

static void gdraw_LinkProgramAndLog(GLuint program) {
    gdraw_real_linkprogram(program);
    GLint status = 0;
    glGetProgramiv(program, GL_LINK_STATUS, &status);
    if (!status) {
        char log[2048] = {0}; GLint len = 0;
        glGetProgramInfoLog(program, (GLsizei)sizeof(log)-1, &len, log);
        __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, "[GDraw GLSL] link FAILED program=%u:\n%s", program, log);
    }
}

// Hook glCreateShader to track type (needed by shader upgrader)
#define glCreateShader gdraw_CreateShaderTracked

// ---- Shader upgrader: GLSL 1.10 → GLSL ES 3.00 ----------------------------
static char* gdraw_strreplace(char* src, const char* find, const char* rep) {
    char* result; char* pos; char* base = src;
    size_t find_len = strlen(find), rep_len = strlen(rep), count = 0;
    char* tmp = src;
    while ((tmp = strstr(tmp, find))) { count++; tmp += find_len; }
    if (!count) return src;
    size_t src_len = strlen(src);
    ptrdiff_t delta = (ptrdiff_t)rep_len - (ptrdiff_t)find_len;
    size_t new_len = src_len + 1;
    if (delta > 0) new_len += (size_t)delta * count; else new_len -= (size_t)(-delta) * count;
    result = (char*)malloc(new_len);
    if (!result) return src;
    tmp = result;
    while ((pos = strstr(src, find))) {
        size_t before = (size_t)(pos - src);
        memcpy(tmp, src, before); tmp += before;
        memcpy(tmp, rep, rep_len); tmp += rep_len;
        src = pos + find_len;
    }
    memcpy(tmp, src, strlen(src) + 1);
    free(base);
    return result;
}

static void gdraw_ShaderSourceUpgraded(GLuint shader, GLsizei count,
                                        const GLchar** strings, const GLint* lengths) {
    size_t total = 0;
    for (int i = 0; i < count; i++)
        total += lengths ? (lengths[i] >= 0 ? (size_t)lengths[i] : strlen(strings[i])) : strlen(strings[i]);
    char* src = (char*)malloc(total + 1);
    if (!src) { gdraw_real_shadersource(shader, count, strings, lengths); return; }
    char* dst = src;
    for (int i = 0; i < count; i++) {
        size_t len = lengths ? (lengths[i] >= 0 ? (size_t)lengths[i] : strlen(strings[i])) : strlen(strings[i]);
        memcpy(dst, strings[i], len); dst += len;
    }
    *dst = '\0';
    int is_vert = (gdraw_get_shader_type(shader) == GL_VERTEX_SHADER);
    // Strip existing #version
    { char* vp = strstr(src, "#version"); if (vp) { char* nl = strchr(vp, '\n'); if (nl) memmove(vp, nl+1, strlen(nl+1)+1); else *vp = '\0'; } }
    src = gdraw_strreplace(src, "texture2DRect", "texture");
    src = gdraw_strreplace(src, "texture2D",     "texture");
    src = gdraw_strreplace(src, "attribute ",  "in ");
    src = gdraw_strreplace(src, "attribute\t", "in\t");
    src = gdraw_strreplace(src, "attribute\n", "in\n");
    if (is_vert) {
        src = gdraw_strreplace(src, "varying ",  "out ");
        src = gdraw_strreplace(src, "varying\t", "out\t");
        src = gdraw_strreplace(src, "varying\n", "out\n");
    } else {
        src = gdraw_strreplace(src, "varying ",  "in ");
        src = gdraw_strreplace(src, "varying\t", "in\t");
        src = gdraw_strreplace(src, "varying\n", "in\n");
        src = gdraw_strreplace(src, "gl_FragData[0]", "_gdraw_frag_out");
        src = gdraw_strreplace(src, "gl_FragColor",   "_gdraw_frag_out");
    }
    // GLSL ES 3.00 — Android target
    const char* header = is_vert
        ? "#version 300 es\nprecision highp float;\n"
        : "#version 300 es\nprecision highp float;\nout vec4 _gdraw_frag_out;\n";
    char* patched = (char*)malloc(strlen(header) + strlen(src) + 4);
    if (!patched) { free(src); gdraw_real_shadersource(shader, count, strings, lengths); return; }
    strcpy(patched, header);
    strcat(patched, src);
    free(src);
    const GLchar* p = (const GLchar*)patched;
    gdraw_real_shadersource(shader, 1, &p, NULL);
    free(patched);
}

// Override glShaderSource with our upgrader
#define glShaderSource gdraw_ShaderSourceUpgraded

// GLES3.0/3.1 missing constants (available in GLES3.2 / extensions)
#ifndef GL_TEXTURE_SWIZZLE_RGBA
#define GL_TEXTURE_SWIZZLE_RGBA 0x8E46
#endif
// glClearDepth doesn't exist in GLES3 — use glClearDepthf
#ifndef glClearDepth
#define glClearDepth(d) glClearDepthf((float)(d))
#endif
#ifndef GL_WRITE_ONLY
#define GL_WRITE_ONLY 0x88B9
#endif
// glMapBuffer doesn't exist in GLES3 — stub it (has_mapbuffer=false so never executed)
static void* gdraw_stub_mapbuffer(GLenum t, GLenum a) { (void)t; (void)a; return NULL; }
#define glMapBuffer gdraw_stub_mapbuffer
// glUnmapBuffer — also GLES3 requires glUnmapBuffer from extension OES_mapbuffer
#ifndef GL_OES_mapbuffer
static GLboolean gdraw_stub_unmapbuffer(GLenum t) { (void)t; return GL_FALSE; }
#define glUnmapBuffer gdraw_stub_unmapbuffer
#endif

// ---- Texture format remapping ----------------------------------------------
static void gdraw_apply_swizzle(GLenum internal_fmt) {
    if (internal_fmt == 0x1906 /* GL_ALPHA */ || internal_fmt == GL_RED) {
        GLint sw[4] = {GL_ZERO, GL_ZERO, GL_ZERO, GL_RED};
        glTexParameteriv(GL_TEXTURE_2D, GL_TEXTURE_SWIZZLE_RGBA, sw);
    } else if (internal_fmt == 0x1909 /* GL_LUMINANCE */) {
        GLint sw[4] = {GL_RED, GL_RED, GL_RED, GL_ONE};
        glTexParameteriv(GL_TEXTURE_2D, GL_TEXTURE_SWIZZLE_RGBA, sw);
    } else if (internal_fmt == 0x190A /* GL_LUMINANCE_ALPHA */) {
        GLint sw[4] = {GL_RED, GL_RED, GL_RED, GL_GREEN};
        glTexParameteriv(GL_TEXTURE_2D, GL_TEXTURE_SWIZZLE_RGBA, sw);
    }
}
static GLenum gdraw_remap_fmt(GLenum fmt) {
    switch (fmt) {
        case 0x1906: return GL_RED;
        case 0x1909: return GL_RED;
        case 0x190A: return GL_RG;
        case 0x8033: return GL_RG;
        case 0x8045: return GL_R8;
        case 0x8048: return GL_RG8;
        case 0x804F: return GL_R8;
        case 0x8050: return GL_R8;
        default:     return fmt;
    }
}
static void gdraw_TexImage2D(GLenum target, GLint level, GLint ifmt, GLsizei w, GLsizei h,
                              GLint border, GLenum fmt, GLenum type, const void* data) {
    if (ifmt == GL_RGBA && data == NULL) ifmt = GL_RGBA8;
    GLenum new_ifmt = gdraw_remap_fmt((GLenum)ifmt);
    GLenum new_fmt  = gdraw_remap_fmt(fmt);
    gdraw_real_teximage2d(target, level, (GLint)new_ifmt, w, h, border, new_fmt, type, data);
    if (new_ifmt != (GLenum)ifmt) gdraw_apply_swizzle((GLenum)ifmt);
}
static void gdraw_TexSubImage2D(GLenum target, GLint level, GLint xoff, GLint yoff,
                                 GLsizei w, GLsizei h, GLenum fmt, GLenum type, const void* data) {
    GLenum new_fmt = gdraw_remap_fmt(fmt);
    gdraw_real_texsubimage2d(target, level, xoff, yoff, w, h, new_fmt, type, data);
}
#define glTexImage2D gdraw_TexImage2D
#define glTexSubImage2D gdraw_TexSubImage2D

// ---- Client vertex array → VBO emulation -----------------------------------
static void gdraw_ClientVAP(GLuint index, GLint size, GLenum type, GLboolean norm, GLsizei stride, const void* ptr) {
    if (gdraw_vao) {
        GLint cur = 0;
        glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &cur);
        if ((GLuint)cur != gdraw_vao) glBindVertexArray(gdraw_vao);
    }
    GLint cur_vbo = 0;
    glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &cur_vbo);
    if (cur_vbo != 0 && cur_vbo != (GLint)gdraw_screenvbo) {
        gdraw_real_vtxattrib(index, size, type, norm, stride, ptr); return;
    }
    if (ptr == NULL) { gdraw_real_vtxattrib(index, size, type, norm, stride, ptr); return; }
    ptrdiff_t offset = gdraw_screenvbo_base
        ? ((const char*)ptr - (const char*)gdraw_screenvbo_base) : -1;
    if (gdraw_screenvbo_base == NULL || offset < 0 || offset >= (ptrdiff_t)gdraw_expected_vbo_size) {
        if (!gdraw_screenvbo) glGenBuffers(1, &gdraw_screenvbo);
        glBindBuffer(GL_ARRAY_BUFFER, gdraw_screenvbo);
        size_t upload_size = gdraw_expected_vbo_size > 0 ? (gdraw_expected_vbo_size + 256) : 65536;
        glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)upload_size, ptr, GL_STREAM_DRAW);
        gdraw_screenvbo_base = ptr;
        gdraw_real_vtxattrib(index, size, type, norm, stride, (const void*)0);
    } else {
        glBindBuffer(GL_ARRAY_BUFFER, gdraw_screenvbo);
        gdraw_real_vtxattrib(index, size, type, norm, stride, (const void*)offset);
    }
}
#define glVertexAttribPointer gdraw_ClientVAP

// ---- IBO emulation ---------------------------------------------------------
static void gdraw_DrawElements(GLenum mode, GLsizei count, GLenum type, const void* indices) {
    GLint cur = 0;
    glGetIntegerv(GL_ELEMENT_ARRAY_BUFFER_BINDING, &cur);
    if (cur == 0 && indices != NULL) {
        if (!gdraw_screenibo) glGenBuffers(1, &gdraw_screenibo);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, gdraw_screenibo);
        size_t isz = (type == GL_UNSIGNED_SHORT) ? 2 : (type == GL_UNSIGNED_BYTE) ? 1 : 4;
        glBufferData(GL_ELEMENT_ARRAY_BUFFER, (GLsizeiptr)(count * isz), indices, GL_STREAM_DRAW);
        gdraw_real_drawelements(mode, count, type, (const void*)0);
    } else {
        gdraw_real_drawelements(mode, count, type, indices);
    }
}
#define glDrawElements gdraw_DrawElements

// ---- Safe glUseProgram(0) --------------------------------------------------
static void gdraw_UseProgramSafe(GLuint prog) {
    if (!prog) {
        if (!gdraw_null_program) {
            const char* vs = "#version 300 es\nvoid main(){gl_Position=vec4(0);}";
            const char* fs = "#version 300 es\nprecision mediump float;\nout vec4 c;\nvoid main(){c=vec4(0);}";
            GLuint v = gdraw_real_createshader(GL_VERTEX_SHADER);
            GLuint f = gdraw_real_createshader(GL_FRAGMENT_SHADER);
            gdraw_real_shadersource(v, 1, &vs, NULL);
            gdraw_real_shadersource(f, 1, &fs, NULL);
            gdraw_real_compileshader(v); gdraw_real_compileshader(f);
            gdraw_null_program = glCreateProgram();
            glAttachShader(gdraw_null_program, v);
            glAttachShader(gdraw_null_program, f);
            gdraw_real_linkprogram(gdraw_null_program);
            glDeleteShader(v); glDeleteShader(f);
        }
        gdraw_real_useprogram(gdraw_null_program);
        return;
    }
    gdraw_real_useprogram(prog);
}
#define glUseProgram gdraw_UseProgramSafe
#define glCompileShader gdraw_CompileShaderAndLog
#define glLinkProgram   gdraw_LinkProgramAndLog

// ---- Depth+stencil attachment fix ------------------------------------------
static void gdraw_FBORenderbufferSafe(GLenum tgt, GLenum attach, GLenum rbtgt, GLuint rb) {
    static GLuint last_depth = 0;
    if (attach == GL_DEPTH_ATTACHMENT) {
        last_depth = rb;
        glFramebufferRenderbuffer(tgt, attach, rbtgt, rb);
    } else if (attach == GL_STENCIL_ATTACHMENT && rb == last_depth && rb != 0) {
        glFramebufferRenderbuffer(tgt, 0x821A /* GL_DEPTH_STENCIL_ATTACHMENT */, rbtgt, rb);
    } else {
        glFramebufferRenderbuffer(tgt, attach, rbtgt, rb);
    }
}
#define glFramebufferRenderbuffer_SAFE gdraw_FBORenderbufferSafe
#define glFramebufferRenderbuffer      gdraw_FBORenderbufferSafe

// GLES3 doesn't have glGetStringi as a function pointer — it's direct
static int hasext_core(const char* name) {
    GLint n = 0;
    glGetIntegerv(GL_NUM_EXTENSIONS, &n);
    for (GLint i = 0; i < n; i++) {
        const char* e = (const char*)glGetStringi(GL_EXTENSIONS, (GLuint)i);
        if (e && strcmp(e, name) == 0) return 1;
    }
    return 0;
}

// ---- Include the main GLES rendering implementation -----------------------
#include "gdraw_gl_shared.inl"

// Restore real vtxattrib after shared.inl (it #define's glVertexAttribPointer)
#undef glVertexAttribPointer
#define glVertexAttribPointer gdraw_real_vtxattrib

// ---- DrawIndexedTriangles / FilterQuad / RenderingBegin hooks ---------------
static gdraw_draw_indexed_triangles* real_DrawIndexedTriangles = NULL;
static void RADLINK hooked_DrawIndexedTriangles(GDrawRenderState* r, GDrawPrimitive* prim,
                                                 GDrawVertexBuffer* buf, GDrawStats* stats) {
    if (buf == NULL && prim != NULL && prim->vertices != NULL) {
        size_t stride = 8;
        if (prim->vertex_format == GDRAW_vformat_v2aa) stride = 16;
        else if (prim->vertex_format == GDRAW_vformat_v2tc2) stride = 16;
        else if (prim->vertex_format == GDRAW_vformat_ihud1) stride = 20;
        gdraw_expected_vbo_size = prim->num_vertices * stride;
    } else {
        gdraw_expected_vbo_size = 0;
    }
    gdraw_screenvbo_base = NULL;
    real_DrawIndexedTriangles(r, prim, buf, stats);
}

static gdraw_filter_quad* real_FilterQuad = NULL;
static void RADLINK hooked_FilterQuad(GDrawRenderState* r, S32 x0, S32 y0, S32 x1, S32 y1, GDrawStats* stats) {
    gdraw_expected_vbo_size = 4 * 20;
    gdraw_screenvbo_base = NULL;
    real_FilterQuad(r, x0, y0, x1, y1, stats);
}

static gdraw_rendering_begin* real_RenderingBegin = NULL;
static void RADLINK hooked_RenderingBegin(void) {
    if (real_RenderingBegin) real_RenderingBegin();
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    OPENGL_CHECK_SITE("RenderingBegin");
}

// ---- Public API ------------------------------------------------------------

// NOTE: gdraw_GL_SetResourceLimits, gdraw_GL_DestroyContext, gdraw_GL_SetTileOrigin,
// gdraw_GL_NoMoreGDrawThisFrame, gdraw_GL_WrappedTexture*, gdraw_GL_MakeTextureFromResource,
// gdraw_GL_DestroyTextureFromResource, gdraw_GL_BeginCustomDraw, gdraw_GL_EndCustomDraw
// are ALL defined by gdraw_shared.inl (included via gdraw_gl_shared.inl above).
// Only gdraw_GL_CreateContext and the 4J custom draw variants need manual definitions.

GDrawFunctions* gdraw_GL_CreateContext(S32 w, S32 h, S32 msaa_samples) {
    static const TextureFormatDesc tex_formats[] = {
        {IFT_FORMAT_rgba_8888,    1, 1, 4, GL_RGBA8,   GL_RGBA,  GL_UNSIGNED_BYTE},
        {IFT_FORMAT_rgba_4444_LE, 1, 1, 2, GL_RGBA4,   GL_RGBA,  GL_UNSIGNED_SHORT_4_4_4_4},
        {IFT_FORMAT_rgba_5551_LE, 1, 1, 2, GL_RGB5_A1, GL_RGBA,  GL_UNSIGNED_SHORT_5_5_5_1},
        // Deprecated formats — remapped to GLES3 equivalents by gdraw_TexImage2D:
        {IFT_FORMAT_la_88, 1, 1, 2, 0x190A, 0x190A, GL_UNSIGNED_BYTE},
        {IFT_FORMAT_i_8,   1, 1, 1, 0x8050, 0x1906, GL_UNSIGNED_BYTE},
        {IFT_FORMAT_l_8,   1, 1, 1, 0x8045, 0x1909, GL_UNSIGNED_BYTE},
        {0, 0, 0, 0, 0, 0, 0},
    };

    load_extensions();
    if (gdraw_vao) glBindVertexArray(gdraw_vao);

    GDrawFunctions* funcs = create_context(w, h);
    if (!funcs) {
        __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, "[GDraw] create_context FAILED");
        return NULL;
    }

    real_DrawIndexedTriangles    = funcs->DrawIndexedTriangles;
    funcs->DrawIndexedTriangles  = hooked_DrawIndexedTriangles;
    real_FilterQuad              = funcs->FilterQuad;
    funcs->FilterQuad            = hooked_FilterQuad;
    real_RenderingBegin          = funcs->RenderingBegin;
    funcs->RenderingBegin        = hooked_RenderingBegin;
    funcs->ClearID               = gdraw_ClearID;

    gdraw->tex_formats                  = tex_formats;
    gdraw->has_mapbuffer                = false;
    gdraw->has_depth24                  = true;
    gdraw->has_texture_max_level        = true;
    gdraw->has_packed_depth_stencil     = true;

    GLint n = 0;
    glGetIntegerv(GL_MAX_TEXTURE_SIZE, &n);
    gdraw->has_conditional_non_power_of_two = (n < 8192);

    if (msaa_samples > 1) {
        glGetIntegerv(GL_MAX_SAMPLES, &n);
        gdraw->multisampling = (msaa_samples < n) ? msaa_samples : n;
    }

    opengl_check();
    __android_log_print(ANDROID_LOG_INFO, LOG_TAG,
        "[GDraw] GLES3 context OK (%dx%d msaa=%d)", w, h, msaa_samples);
    return funcs;
}

// 4J-specific custom draw variants (not generated by gdraw_shared.inl)
void gdraw_GL_BeginCustomDraw_4J(struct IggyCustomDrawCallbackRegion* region, float* matrix) {
    if (!region || !matrix || !gdraw) return;
    if (gdraw_vao) glBindVertexArray(gdraw_vao);
    clear_renderstate();
    // The GFx bridge synthesizes regions from AS3 display objects and has no
    // native GDraw object-to-world matrix. Keep the screen-space matrix supplied
    // by ConsoleUIController for those regions.
    if (region->o2w) {
        gdraw_GetObjectSpaceMatrix(matrix, region->o2w, gdraw->projection, depth_from_id(0), 0);
    }
}

void gdraw_GL_CalculateCustomDraw_4J(struct IggyCustomDrawCallbackRegion* region, float* matrix) {
    gdraw_GetObjectSpaceMatrix(matrix, region->o2w, gdraw->projection, 0.0f, 0);
}

// ---- Iggy GDraw callbacks --------------------------------------------------
#ifndef _ENABLEIGGY
void* IggyGDrawMallocAnnotated(SINTa size, const char* file, int line) {
    (void)file; (void)line;
    return malloc((size_t)size);
}

void IggyGDrawFree(void* ptr) { free(ptr); }

void IggyGDrawSendWarning(Iggy* f, char const* message, ...) {
    (void)f;
    char buf[512];
    va_list args;
    va_start(args, message);
    vsnprintf(buf, sizeof(buf), message, args);
    va_end(args);
    __android_log_print(ANDROID_LOG_WARN, LOG_TAG, "[Iggy GDraw] %s", buf);
}

void IggyDiscardVertexBufferCallback(void* owner, void* buf) {
    (void)owner; (void)buf;
}
#endif
