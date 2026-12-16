#define _GNU_SOURCE
/* No GPU pixels: verify that each exported frame gets a new GL allocation,
 * rather than overwriting storage still held by FFmpeg or the preview. */
#include "../../src/media/kms-gpu-compositor.c"
#include <assert.h>
static GLuint next_texture, bound_texture, attached_texture;
static unsigned allocations, deletions;
static bool out_of_memory;
static unsigned black_clears;
EGLAPI EGLBoolean EGLAPIENTRY eglMakeCurrent(EGLDisplay display, EGLSurface draw,
    EGLSurface read, EGLContext context) {
  (void)display; (void)draw; (void)read; (void)context; return EGL_TRUE;
}
GL_APICALL void GL_APIENTRY glViewport(GLint x, GLint y, GLsizei width, GLsizei height) {
  assert(!x && !y && width == 64 && height == 64);
}
GL_APICALL void GL_APIENTRY glDisable(GLenum capability) { assert(capability == GL_BLEND); }
GL_APICALL void GL_APIENTRY glClearColor(GLfloat r, GLfloat g, GLfloat b, GLfloat a) {
  assert(r == 0 && g == 0 && b == 0 && a == 1);
}
GL_APICALL void GL_APIENTRY glClear(GLbitfield mask) {
  assert(mask == GL_COLOR_BUFFER_BIT); black_clears++;
}
GL_APICALL void GL_APIENTRY glFinish(void) {}
static EGLImageKHR create_black_image(EGLDisplay d, EGLContext c, EGLenum target,
    EGLClientBuffer buffer, const EGLint *attributes) {
  (void)d; (void)c; (void)buffer; (void)attributes;
  assert(target == EGL_GL_TEXTURE_2D_KHR); return (EGLImageKHR)(uintptr_t)1;
}
static EGLBoolean destroy_black_image(EGLDisplay d, EGLImageKHR image) {
  (void)d; assert(image != EGL_NO_IMAGE_KHR); return EGL_TRUE;
}
static EGLBoolean query_black(EGLDisplay d, EGLImageKHR image, int *format,
    int *planes, EGLuint64KHR *modifier) {
  (void)d; (void)image; *format = DRM_FORMAT_ABGR8888; *planes = 1; *modifier = 0;
  return EGL_TRUE;
}
static EGLBoolean export_black(EGLDisplay d, EGLImageKHR image, int *fds,
    EGLint *pitches, EGLint *offsets) {
  (void)d; (void)image; fds[0] = dup(STDIN_FILENO); pitches[0] = 256; offsets[0] = 0;
  return fds[0] >= 0 ? EGL_TRUE : EGL_FALSE;
}
GL_APICALL void GL_APIENTRY glGenTextures(GLsizei count, GLuint *textures) {
  assert(count == 1); *textures = ++next_texture;
}
GL_APICALL void GL_APIENTRY glBindTexture(GLenum target, GLuint texture) {
  assert(target == GL_TEXTURE_2D); bound_texture = texture;
}
GL_APICALL void GL_APIENTRY glTexParameteri(GLenum target, GLenum name, GLint value) {
  (void)name; (void)value; assert(target == GL_TEXTURE_2D && bound_texture);
}
GL_APICALL void GL_APIENTRY glTexImage2D(GLenum target, GLint level, GLint internal,
    GLsizei width, GLsizei height, GLint border, GLenum format, GLenum type, const void *pixels) {
  assert(target == GL_TEXTURE_2D && !level && !border && internal == GL_RGBA && format == GL_RGBA);
  assert(width == 64 && height == 64 && type == GL_UNSIGNED_BYTE && !pixels);
  allocations++;
}
GL_APICALL void GL_APIENTRY glBindFramebuffer(GLenum target, GLuint framebuffer) {
  assert(target == GL_FRAMEBUFFER && framebuffer == 7);
}
GL_APICALL void GL_APIENTRY glFramebufferTexture2D(GLenum target, GLenum attachment,
    GLenum texture_target, GLuint texture, GLint level) {
  assert(target == GL_FRAMEBUFFER && attachment == GL_COLOR_ATTACHMENT0 && texture_target == GL_TEXTURE_2D && !level);
  attached_texture = texture;
}
GL_APICALL GLenum GL_APIENTRY glGetError(void) { return out_of_memory ? GL_OUT_OF_MEMORY : GL_NO_ERROR; }
GL_APICALL GLenum GL_APIENTRY glCheckFramebufferStatus(GLenum target) {
  assert(target == GL_FRAMEBUFFER); return GL_FRAMEBUFFER_COMPLETE;
}
GL_APICALL void GL_APIENTRY glDeleteTextures(GLsizei count, const GLuint *textures) {
  assert(count == 1 && *textures); deletions++;
}
int main(void) {
  struct tms_kms_gpu_compositor c = {.width = 64, .height = 64, .framebuffer = 7};
  char error[256] = {0};
  assert(!allocate_output_texture(&c, error, sizeof(error)));
  GLuint first_frame = c.output_texture;
  assert(first_frame && attached_texture == first_frame && allocations == 1 && !deletions);
  assert(!allocate_output_texture(&c, error, sizeof(error)));
  assert(c.output_texture != first_frame && attached_texture == c.output_texture && allocations == 2 && deletions == 1);
  GLuint second_frame = c.output_texture;
  out_of_memory = true;
  assert(allocate_output_texture(&c, error, sizeof(error)) < 0);
  assert(c.output_texture == second_frame && deletions == 2);
  assert(strstr(error, "allocation failed"));
  out_of_memory = false;
  c.create_image = create_black_image; c.destroy_image = destroy_black_image;
  c.export_query = query_black; c.export_image = export_black;
  struct tms_gpu_frame black = {.fd = -1};
  assert(!tms_kms_gpu_compositor_render_layers_timestamped(&c, 64, 64,
      NULL, NULL, 0, NULL, 0, 1234, &black, error, sizeof(error)));
  assert(black_clears == 1 && black.fd >= 0 && black.monotonic_ns == 1234);
  assert(black.width == 64 && black.height == 64);
  tms_gpu_frame_close(&black);
  assert(tms_kms_gpu_compositor_render_layers_timestamped(&c, 64, 64,
      NULL, NULL, 0, NULL, 1, 1235, &black, error, sizeof(error)) < 0);
  puts("GPU output allocation ownership fixture passed (GL calls mocked)");
  return 0;
}
