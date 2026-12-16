#define _GNU_SOURCE
#include "kms-gpu-compositor.h"
#include "kms-vulkan-copy.h"

#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES2/gl2.h>
#include <GLES2/gl2ext.h>
#include <errno.h>
#include <dirent.h>
#include <limits.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <libdrm/drm_fourcc.h>
#include <xf86drmMode.h>

typedef EGLImageKHR (*create_image_fn)(EGLDisplay, EGLContext, EGLenum, EGLClientBuffer, const EGLint *);
typedef EGLBoolean (*destroy_image_fn)(EGLDisplay, EGLImageKHR);
typedef void (*image_target_texture_fn)(GLenum, GLeglImageOES);
typedef EGLBoolean (*export_query_fn)(EGLDisplay, EGLImageKHR, int *, int *, EGLuint64KHR *);
typedef EGLBoolean (*export_image_fn)(EGLDisplay, EGLImageKHR, int *, EGLint *, EGLint *);
typedef EGLBoolean (*query_devices_fn)(EGLint, EGLDeviceEXT *, EGLint *);
typedef const char *(*query_device_string_fn)(EGLDeviceEXT, EGLint);
typedef EGLDisplay (*get_platform_display_fn)(EGLenum, void *, const EGLAttrib *);

#define TMS_OVERLAY_PLANE_TYPE_BASE 0x544d5300u
#define TMS_OVERLAY_LAYER_COUNT 4u

struct overlay_texture_cache {
  GLuint texture;
  uint32_t width, height;
  uint64_t timestamp_ns;
  struct tms_kms_plane plane;
  bool active;
};

struct tms_kms_gpu_compositor {
  uint32_t width, height;
  EGLDisplay display;
  EGLContext context;
  EGLSurface surface;
  GLuint program, framebuffer, output_texture, overlay_framebuffer;
  GLuint mask_texture;
  int32_t mask_x, mask_y;
  uint32_t mask_w, mask_h;
  struct overlay_texture_cache overlays[TMS_OVERLAY_LAYER_COUNT];
  GLuint yuv_program;
  GLint position_at, texcoord_at, sampler_at, opacity_at, opaque_at;
  GLint yuv_position_at, yuv_texcoord_at, yuv_sampler_at, yuv_opacity_at, yuv_opaque_at;
  create_image_fn create_image;
  destroy_image_fn destroy_image;
  image_target_texture_fn image_target_texture;
  export_query_fn export_query;
  export_image_fn export_image;
  char render_node[128];
  bool has_modifiers;
  bool has_export;
  struct tms_kms_vulkan_copy *vulkan_copy;
  uint64_t vulkan_copies;
};

uint32_t tms_kms_gpu_compositor_abi_version(void) { return TMS_KMS_GPU_COMPOSITOR_ABI_VERSION; }
uint64_t tms_kms_gpu_compositor_vulkan_copies(const struct tms_kms_gpu_compositor *c) {
  return c ? c->vulkan_copies : 0;
}
const char *tms_kms_gpu_compositor_render_node(const struct tms_kms_gpu_compositor *c) {
  return c ? c->render_node : NULL;
}

static void set_error(char *error, size_t size, const char *message) {
  if (error && size) snprintf(error, size, "%.*s", (int)(size - 1), message ? message : "GPU compositor error");
}

static bool has_extension(const char *extensions, const char *name) {
  if (!extensions || !name || !*name || strchr(name, ' ')) return false;
  size_t length = strlen(name);
  const char *at = extensions;
  while ((at = strstr(at, name)) != NULL) {
    if ((at == extensions || at[-1] == ' ') && (at[length] == '\0' || at[length] == ' ')) return true;
    at += length;
  }
  return false;
}

static EGLDisplay open_vendor_egl_display(char *render_node, size_t render_node_size,
                                       int expected_card_minor,
                                       char *error, size_t error_size) {
  const char *client_extensions = eglQueryString(EGL_NO_DISPLAY, EGL_EXTENSIONS);
  if (!has_extension(client_extensions, "EGL_EXT_device_base") ||
      !has_extension(client_extensions, "EGL_EXT_platform_device")) {
    set_error(error, error_size, "EGL cannot enumerate DRM render-node devices"); return EGL_NO_DISPLAY;
  }
  query_devices_fn query_devices = (query_devices_fn)eglGetProcAddress("eglQueryDevicesEXT");
  query_device_string_fn query_device_string = (query_device_string_fn)eglGetProcAddress("eglQueryDeviceStringEXT");
  get_platform_display_fn get_platform_display = (get_platform_display_fn)eglGetProcAddress("eglGetPlatformDisplayEXT");
  if (!query_devices || !query_device_string || !get_platform_display) {
    set_error(error, error_size, "EGL device enumeration entry points are unavailable"); return EGL_NO_DISPLAY;
  }
  EGLint count = 0;
  if (!query_devices(0, NULL, &count) || count <= 0 || count > 64) {
    set_error(error, error_size, "EGL found no DRM render devices"); return EGL_NO_DISPLAY;
  }
  EGLDeviceEXT devices[64];
  if (!query_devices(count, devices, &count)) {
    set_error(error, error_size, "EGL could not enumerate DRM render devices"); return EGL_NO_DISPLAY;
  }
  for (EGLint i = 0; i < count; i++) {
    const char *device_extensions =
        query_device_string(devices[i], EGL_EXTENSIONS);
    if (!has_extension(device_extensions, "EGL_EXT_device_drm_render_node"))
      continue;
    const char *node = query_device_string(devices[i], EGL_DRM_RENDER_NODE_FILE_EXT);
    if (!node || strncmp(node, "/dev/dri/renderD", 15) != 0 || strlen(node) >= render_node_size) continue;
    const char *base = strrchr(node, '/');
    if (!base || strncmp(base + 1, "renderD", 7) != 0) continue;
    char device_path[256], vendor_path[320], render_device[PATH_MAX];
    int n = snprintf(device_path, sizeof(device_path), "/sys/class/drm/%s/device", base + 1);
    if (n <= 0 || (size_t)n >= sizeof(device_path) || !realpath(device_path, render_device)) continue;
    if (expected_card_minor >= 0) {
      bool matches_card = false;
      DIR *drm_dir = opendir("/sys/class/drm");
      if (!drm_dir) continue;
      struct dirent *entry;
      while ((entry = readdir(drm_dir))) {
        unsigned card_num; char tail;
        if (sscanf(entry->d_name, "card%u%c", &card_num, &tail) != 1) continue;
        char dev_file[320], card_device_path[320], card_device[PATH_MAX];
        n = snprintf(dev_file, sizeof(dev_file), "/sys/class/drm/%s/dev", entry->d_name);
        if (n <= 0 || (size_t)n >= sizeof(dev_file)) continue;
        FILE *dev = fopen(dev_file, "r");
        if (!dev) continue;
        unsigned major_number = 0, minor_number = 0;
        bool parsed = fscanf(dev, "%u:%u", &major_number, &minor_number) == 2;
        fclose(dev);
        if (!parsed || minor_number != (unsigned)expected_card_minor) continue;
        n = snprintf(card_device_path, sizeof(card_device_path), "/sys/class/drm/%s/device", entry->d_name);
        if (n <= 0 || (size_t)n >= sizeof(card_device_path) || !realpath(card_device_path, card_device)) continue;
        matches_card = strcmp(render_device, card_device) == 0;
        break;
      }
      closedir(drm_dir);
      if (!matches_card) continue;
    }
    n = snprintf(vendor_path, sizeof(vendor_path), "%s/vendor", device_path);
    if (n <= 0 || (size_t)n >= sizeof(vendor_path)) continue;
    FILE *vendor_file = fopen(vendor_path, "r");
    if (!vendor_file) continue;
    char vendor[32] = {0};
    const bool supported_vendor = fgets(vendor, sizeof(vendor), vendor_file) &&
        (strcmp(vendor, "0x1002\n") == 0 || strcmp(vendor, "0x1002") == 0 ||
         strcmp(vendor, "0x8086\n") == 0 || strcmp(vendor, "0x8086") == 0);
    fclose(vendor_file);
    if (!supported_vendor) continue;
    EGLDisplay display = get_platform_display(EGL_PLATFORM_DEVICE_EXT, devices[i], NULL);
    if (display == EGL_NO_DISPLAY) continue;
    snprintf(render_node, render_node_size, "%s", node);
    return display;
  }
  set_error(error, error_size, "No EGL render node backed by a supported AMD/Intel GPU is available; refusing software rendering");
  return EGL_NO_DISPLAY;
}

static GLuint compile_shader(GLenum type, const char *source, char *error, size_t error_size) {
  GLuint shader = glCreateShader(type);
  if (!shader) { set_error(error, error_size, "Could not allocate a GLES shader"); return 0; }
  glShaderSource(shader, 1, &source, NULL); glCompileShader(shader);
  GLint ok = GL_FALSE; glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
  if (ok != GL_TRUE) {
    char log[1024] = {0}; GLsizei used = 0; glGetShaderInfoLog(shader, sizeof(log) - 1, &used, log);
    set_error(error, error_size, log[0] ? log : "GLES shader compilation failed"); glDeleteShader(shader); return 0;
  }
  return shader;
}

static GLuint create_program(char *error, size_t error_size) {
  static const char vertex_source[] =
      "attribute vec2 a_position;\n"
      "attribute vec2 a_texcoord;\n"
      "varying vec2 v_texcoord;\n"
      "void main(){ gl_Position=vec4(a_position,0.0,1.0); v_texcoord=a_texcoord; }\n";
  static const char fragment_source[] =
      "precision mediump float;\n"
      "varying vec2 v_texcoord;\n"
      "uniform sampler2D u_texture;\n"
      "uniform float u_opacity;\n"
      "uniform float u_opaque;\n"
      "void main(){ vec4 c=texture2D(u_texture,v_texcoord); if(u_opaque>0.5)c.a=1.0; gl_FragColor=vec4(c.rgb,c.a*u_opacity); }\n";
  GLuint vertex = compile_shader(GL_VERTEX_SHADER, vertex_source, error, error_size);
  if (!vertex) return 0;
  GLuint fragment = compile_shader(GL_FRAGMENT_SHADER, fragment_source, error, error_size);
  if (!fragment) { glDeleteShader(vertex); return 0; }
  GLuint program = glCreateProgram();
  glAttachShader(program, vertex); glAttachShader(program, fragment); glLinkProgram(program);
  glDeleteShader(vertex); glDeleteShader(fragment);
  GLint linked = GL_FALSE; glGetProgramiv(program, GL_LINK_STATUS, &linked);
  if (linked != GL_TRUE) {
    char log[1024] = {0}; GLsizei used = 0; glGetProgramInfoLog(program, sizeof(log) - 1, &used, log);
    set_error(error, error_size, log[0] ? log : "GLES program link failed"); glDeleteProgram(program); return 0;
  }
  return program;
}

static GLuint create_yuv_program(char *error, size_t error_size) {
  static const char vertex_source[] =
      "attribute vec2 a_position;\n"
      "attribute vec2 a_texcoord;\n"
      "varying vec2 v_texcoord;\n"
      "void main(){ gl_Position=vec4(a_position,0.0,1.0); v_texcoord=a_texcoord; }\n";
  static const char fragment_source[] =
      "#extension GL_OES_EGL_image_external : require\n"
      "precision mediump float;\n"
      "varying vec2 v_texcoord;\n"
      "uniform samplerExternalOES u_texture;\n"
      "uniform float u_opacity;\n"
      "uniform float u_opaque;\n"
      "void main(){ vec4 c=texture2D(u_texture,v_texcoord); if(u_opaque>0.5)c.a=1.0; gl_FragColor=vec4(c.rgb,c.a*u_opacity); }\n";
  GLuint vertex = compile_shader(GL_VERTEX_SHADER, vertex_source, error, error_size);
  if (!vertex) return 0;
  GLuint fragment = compile_shader(GL_FRAGMENT_SHADER, fragment_source, error, error_size);
  if (!fragment) { glDeleteShader(vertex); return 0; }
  GLuint program = glCreateProgram(); glAttachShader(program, vertex); glAttachShader(program, fragment); glLinkProgram(program);
  glDeleteShader(vertex); glDeleteShader(fragment);
  GLint linked = GL_FALSE; glGetProgramiv(program, GL_LINK_STATUS, &linked);
  if (linked != GL_TRUE) {
    char log[1024] = {0}; GLsizei used = 0; glGetProgramInfoLog(program, sizeof(log) - 1, &used, log);
    set_error(error, error_size, log[0] ? log : "YUV GLES program link failed"); glDeleteProgram(program); return 0;
  }
  return program;
}

static bool supported_rgb(uint32_t format, bool *opaque) {
  switch (format) {
    case DRM_FORMAT_XRGB8888: case DRM_FORMAT_XBGR8888:
    case DRM_FORMAT_XRGB2101010: case DRM_FORMAT_XBGR2101010:
      *opaque = true; return true;
    case DRM_FORMAT_ARGB8888: case DRM_FORMAT_ABGR8888:
    case DRM_FORMAT_RGBA8888: case DRM_FORMAT_BGRA8888:
    case DRM_FORMAT_ARGB2101010: case DRM_FORMAT_ABGR2101010:
      *opaque = false; return true;
    default: return false;
  }
}

static uint32_t format_plane_count(uint32_t format) {
  switch (format) {
    case DRM_FORMAT_NV12: case DRM_FORMAT_NV21: return 2;
    case DRM_FORMAT_YUV420: case DRM_FORMAT_YVU420: return 3;
    default: return 0;
  }
}

static EGLImageKHR import_plane(struct tms_kms_gpu_compositor *c,
    const struct tms_kms_plane *p, const int *fds, bool *opaque, bool *external,
    char *error, size_t error_size) {
  *external = format_plane_count(p->format) != 0;
  if (*external) {
    if (!has_extension(eglQueryString(c->display, EGL_EXTENSIONS), "EGL_EXT_image_dma_buf_import") ||
        !has_extension((const char *)glGetString(GL_EXTENSIONS), "GL_OES_EGL_image_external") ||
        p->fd_count < format_plane_count(p->format)) {
      set_error(error, error_size, "YUV DMA-BUF import requires GLES external-image support and all modifier planes"); return EGL_NO_IMAGE_KHR;
    }
    *opaque = true;
  } else if (!p->fd_count || !supported_rgb(p->format, opaque)) {
    set_error(error, error_size, "KMS plane pixel format is not supported by the GPU compositor yet"); return EGL_NO_IMAGE_KHR;
  }
  EGLint attrs[64]; size_t at = 0;
#define ATTR(k,v) do { attrs[at++] = (k); attrs[at++] = (EGLint)(v); } while (0)
  ATTR(EGL_WIDTH, p->width); ATTR(EGL_HEIGHT, p->height);
  ATTR(EGL_LINUX_DRM_FOURCC_EXT, p->format);
  ATTR(EGL_DMA_BUF_PLANE0_FD_EXT, fds[0]);
  ATTR(EGL_DMA_BUF_PLANE0_OFFSET_EXT, p->offsets[0]);
  ATTR(EGL_DMA_BUF_PLANE0_PITCH_EXT, p->pitches[0]);
  const uint64_t modifier = ((uint64_t)p->modifier_hi << 32) | p->modifier_lo;
  if (c->has_modifiers && modifier != DRM_FORMAT_MOD_INVALID) {
    attrs[at++] = EGL_DMA_BUF_PLANE0_MODIFIER_LO_EXT; attrs[at++] = (EGLint)p->modifier_lo;
    attrs[at++] = EGL_DMA_BUF_PLANE0_MODIFIER_HI_EXT; attrs[at++] = (EGLint)p->modifier_hi;
  } else if (!c->has_modifiers && modifier != DRM_FORMAT_MOD_INVALID && modifier != DRM_FORMAT_MOD_LINEAR) {
    set_error(error, error_size, "The EGL driver cannot import KMS DRM modifiers"); return EGL_NO_IMAGE_KHR;
  }
  const EGLint fd_attrs[] = {
    EGL_DMA_BUF_PLANE1_FD_EXT, EGL_DMA_BUF_PLANE2_FD_EXT,
    EGL_DMA_BUF_PLANE3_FD_EXT
  };
  const EGLint offset_attrs[] = {
    EGL_DMA_BUF_PLANE1_OFFSET_EXT, EGL_DMA_BUF_PLANE2_OFFSET_EXT,
    EGL_DMA_BUF_PLANE3_OFFSET_EXT
  };
  const EGLint pitch_attrs[] = {
    EGL_DMA_BUF_PLANE1_PITCH_EXT, EGL_DMA_BUF_PLANE2_PITCH_EXT,
    EGL_DMA_BUF_PLANE3_PITCH_EXT
  };
  const EGLint mod_lo_attrs[] = {
    EGL_DMA_BUF_PLANE1_MODIFIER_LO_EXT, EGL_DMA_BUF_PLANE2_MODIFIER_LO_EXT,
    EGL_DMA_BUF_PLANE3_MODIFIER_LO_EXT
  };
  const EGLint mod_hi_attrs[] = {
    EGL_DMA_BUF_PLANE1_MODIFIER_HI_EXT, EGL_DMA_BUF_PLANE2_MODIFIER_HI_EXT,
    EGL_DMA_BUF_PLANE3_MODIFIER_HI_EXT
  };
  for (uint32_t i = 1; i < p->fd_count; i++) {
    attrs[at++] = fd_attrs[i - 1]; attrs[at++] = fds[i];
    attrs[at++] = offset_attrs[i - 1]; attrs[at++] = p->offsets[i];
    attrs[at++] = pitch_attrs[i - 1]; attrs[at++] = p->pitches[i];
    if (c->has_modifiers && modifier != DRM_FORMAT_MOD_INVALID) {
      attrs[at++] = mod_lo_attrs[i - 1]; attrs[at++] = (EGLint)p->modifier_lo;
      attrs[at++] = mod_hi_attrs[i - 1]; attrs[at++] = (EGLint)p->modifier_hi;
    }
  }
  if (*external) {
    EGLint color_space = p->color_encoding == 2 ? EGL_ITU_REC2020_EXT :
        p->color_encoding == 1 ? EGL_ITU_REC709_EXT : EGL_ITU_REC601_EXT;
    ATTR(EGL_YUV_COLOR_SPACE_HINT_EXT, color_space);
    ATTR(EGL_SAMPLE_RANGE_HINT_EXT, p->color_range == 1 ? EGL_YUV_FULL_RANGE_EXT : EGL_YUV_NARROW_RANGE_EXT);
    ATTR(EGL_YUV_CHROMA_HORIZONTAL_SITING_HINT_EXT, EGL_YUV_CHROMA_SITING_0_5_EXT);
    ATTR(EGL_YUV_CHROMA_VERTICAL_SITING_HINT_EXT, EGL_YUV_CHROMA_SITING_0_5_EXT);
  }
  attrs[at] = EGL_NONE;
#undef ATTR
  EGLImageKHR image = c->create_image(c->display, EGL_NO_CONTEXT, EGL_LINUX_DMA_BUF_EXT,
      (EGLClientBuffer)0, attrs);
  if (image == EGL_NO_IMAGE_KHR && error && error_size) {
    const EGLint egl_error = eglGetError();
    snprintf(error, error_size,
        "EGL could not import KMS DMA-BUF: fourcc=%c%c%c%c %ux%u pitch=%u offset=%u modifier=%016llx egl_error=0x%04x",
        (char)(p->format & 0xff), (char)((p->format >> 8) & 0xff),
        (char)((p->format >> 16) & 0xff), (char)((p->format >> 24) & 0xff),
        p->width, p->height, p->pitches[0], p->offsets[0],
        (unsigned long long)modifier, (unsigned)egl_error);
  }
  return image;
}

/* Some AMD scanout modifiers can be imported by RADV but not EGL. Blit into
 * an EGL-owned texture on the same device instead of mapping the framebuffer
 * on the CPU or changing capture backends. The Vulkan helper checks the exact
 * source and destination layouts and waits for completion before GLES reads. */
static GLuint copy_plane_to_texture(struct tms_kms_gpu_compositor *c,
    const struct tms_kms_plane *source, const int *source_fds,
    char *error, size_t error_size) {
  if (!c->vulkan_copy) {
    c->vulkan_copy = tms_kms_vulkan_copy_create(c->render_node, error, error_size);
    if (!c->vulkan_copy) return 0;
  }
  GLuint texture = 0;
  glGenTextures(1, &texture);
  glBindTexture(GL_TEXTURE_2D, texture);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
  glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, source->width, source->height, 0,
      GL_RGBA, GL_UNSIGNED_BYTE, NULL);
  if (!texture || glGetError() != GL_NO_ERROR) {
    if (texture) glDeleteTextures(1, &texture);
    set_error(error, error_size, "Cannot allocate the GPU scanout snapshot texture"); return 0;
  }
  glFinish();
  const EGLint attrs[] = {EGL_IMAGE_PRESERVED_KHR, EGL_TRUE, EGL_NONE};
  EGLImageKHR image = c->create_image(c->display, c->context,
      EGL_GL_TEXTURE_2D_KHR, (EGLClientBuffer)(uintptr_t)texture, attrs);
  int fourcc = 0, count = 0, descriptors[4] = {-1, -1, -1, -1};
  EGLint pitches[4] = {0}, offsets[4] = {0}; EGLuint64KHR modifier = 0;
  bool exported = image != EGL_NO_IMAGE_KHR &&
      c->export_query(c->display, image, &fourcc, &count, &modifier) && count > 0 && count <= 4 &&
      c->export_image(c->display, image, descriptors, pitches, offsets);
  struct tms_kms_plane destination = {.format = (uint32_t)fourcc,
      .width = source->width, .height = source->height, .fd_count = (uint32_t)count,
      .modifier_hi = (uint32_t)(modifier >> 32), .modifier_lo = (uint32_t)modifier};
  for (int i = 0; exported && i < count; i++) {
    if (descriptors[i] < 0 || pitches[i] <= 0 || offsets[i] < 0) { exported = false; break; }
    destination.pitches[i] = (uint32_t)pitches[i]; destination.offsets[i] = (uint32_t)offsets[i];
  }
  int result = -1;
  if (exported) result = tms_kms_vulkan_copy_rgb(c->vulkan_copy, source,
      source_fds, &destination, descriptors, error, error_size);
  else set_error(error, error_size, "Cannot export the EGL snapshot texture for a Vulkan GPU blit");
  for (size_t i = 0; i < 4; i++) if (descriptors[i] >= 0) close(descriptors[i]);
  if (result == 0) {
    /* Import a fresh EGLImage sibling after the foreign GPU write. Sampling
     * the original GL texture without re-import could retain stale caches. */
    GLuint sampled = 0;
    glGenTextures(1, &sampled); glBindTexture(GL_TEXTURE_2D, sampled);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    c->image_target_texture(GL_TEXTURE_2D, (GLeglImageOES)image);
    if (!sampled || glGetError() != GL_NO_ERROR) {
      if (sampled) glDeleteTextures(1, &sampled);
      set_error(error, error_size, "Cannot acquire the Vulkan snapshot for GLES sampling");
      result = -1;
    } else {
      glDeleteTextures(1, &texture); texture = sampled;
    }
  }
  if (image != EGL_NO_IMAGE_KHR) c->destroy_image(c->display, image);
  if (result != 0) { glDeleteTextures(1, &texture); return 0; }
  c->vulkan_copies++;
  if (error && error_size) error[0] = '\0';
  return texture;
}

struct draw_plane { uint32_t index; int64_t zpos; };

static int allocate_output_texture(struct tms_kms_gpu_compositor *c,
    char *error, size_t error_size) {
  GLuint texture = 0;
  glGenTextures(1, &texture); glBindTexture(GL_TEXTURE_2D, texture);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
  glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, c->width, c->height, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
  glBindFramebuffer(GL_FRAMEBUFFER, c->framebuffer);
  glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texture, 0);
  if (!texture || glGetError() != GL_NO_ERROR ||
      glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
    if (texture) glDeleteTextures(1, &texture);
    set_error(error, error_size, "EGL RGBA render target allocation failed"); return -1;
  }
  /* Exported DMA-BUFs keep the previous allocation alive for FFmpeg/preview.
   * Never render into that allocation again while an external reader holds it. */
  if (c->output_texture) glDeleteTextures(1, &c->output_texture);
  c->output_texture = texture;
  return 0;
}

static void sort_planes(struct draw_plane *items, uint32_t count) {
  for (uint32_t i = 1; i < count; i++) {
    struct draw_plane item = items[i]; uint32_t j = i;
    while (j && items[j - 1].zpos > item.zpos) { items[j] = items[j - 1]; j--; }
    items[j] = item;
  }
}

static bool map_plane_uv(uint32_t property, float s, float t, float *u, float *v) {
  const uint32_t rotations = DRM_MODE_ROTATE_0 | DRM_MODE_ROTATE_90 | DRM_MODE_ROTATE_180 | DRM_MODE_ROTATE_270;
  const uint32_t rotation = property & rotations;
  if (!rotation || (rotation & (rotation - 1))) return false;
  switch (rotation) {
    case DRM_MODE_ROTATE_0: *u = s; *v = t; break;
    case DRM_MODE_ROTATE_90: *u = t; *v = 1.f - s; break;
    case DRM_MODE_ROTATE_180: *u = 1.f - s; *v = 1.f - t; break;
    case DRM_MODE_ROTATE_270: *u = 1.f - t; *v = s; break;
    default: return false;
  }
  if (property & DRM_MODE_REFLECT_X) *u = 1.f - *u;
  if (property & DRM_MODE_REFLECT_Y) *v = 1.f - *v;
  const uint32_t known = rotations | DRM_MODE_REFLECT_X | DRM_MODE_REFLECT_Y;
  return (property & ~known) == 0;
}

struct tms_kms_gpu_compositor *tms_kms_gpu_compositor_create(
    uint32_t width, uint32_t height, char *error, size_t error_size) {
  return tms_kms_gpu_compositor_create_for_display(width, height, 0, error, error_size);
}

struct tms_kms_gpu_compositor *tms_kms_gpu_compositor_create_for_display(
    uint32_t width, uint32_t height, uint64_t display_id,
    char *error, size_t error_size) {
  if (!width || !height || width > 8192 || height > 8192) {
    set_error(error, error_size, "Invalid GPU compositor output dimensions"); return NULL;
  }
  struct tms_kms_gpu_compositor *c = calloc(1, sizeof(*c));
  if (!c) { set_error(error, error_size, "Out of memory creating GPU compositor"); return NULL; }
  c->width = width; c->height = height; c->display = EGL_NO_DISPLAY;
  c->context = EGL_NO_CONTEXT; c->surface = EGL_NO_SURFACE;
  const int card_minor = display_id ? (int)(uint32_t)(display_id >> 32) : -1;
  c->display = open_vendor_egl_display(c->render_node, sizeof(c->render_node), card_minor, error, error_size);
  if (c->display == EGL_NO_DISPLAY) goto fail;
  if (c->display == EGL_NO_DISPLAY || !eglInitialize(c->display, NULL, NULL)) {
    set_error(error, error_size, "Cannot initialize the selected GPU EGL context"); goto fail;
  }
  const char *egl_ext = eglQueryString(c->display, EGL_EXTENSIONS);
  const char *gl_ext = NULL;
  if (!has_extension(egl_ext, "EGL_EXT_image_dma_buf_import") ||
      !has_extension(egl_ext, "EGL_MESA_image_dma_buf_export")) {
    set_error(error, error_size, "EGL DMA-BUF import/export extensions are required"); goto fail;
  }
  c->has_modifiers = has_extension(egl_ext, "EGL_EXT_image_dma_buf_import_modifiers");
  c->create_image = (create_image_fn)eglGetProcAddress("eglCreateImageKHR");
  c->destroy_image = (destroy_image_fn)eglGetProcAddress("eglDestroyImageKHR");
  c->image_target_texture = (image_target_texture_fn)eglGetProcAddress("glEGLImageTargetTexture2DOES");
  c->export_query = (export_query_fn)eglGetProcAddress("eglExportDMABUFImageQueryMESA");
  c->export_image = (export_image_fn)eglGetProcAddress("eglExportDMABUFImageMESA");
  if (!c->create_image || !c->destroy_image || !c->image_target_texture || !c->export_query || !c->export_image) {
    set_error(error, error_size, "Required EGL DMA-BUF entry points are missing"); goto fail;
  }
  c->has_export = true;
  EGLint config_attrs[] = { EGL_SURFACE_TYPE, EGL_PBUFFER_BIT, EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT,
    EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8, EGL_NONE };
  EGLConfig config; EGLint config_count = 0;
  if (!eglChooseConfig(c->display, config_attrs, &config, 1, &config_count) || config_count != 1) {
    set_error(error, error_size, "No EGL configuration supports an RGBA GPU render target"); goto fail;
  }
  if (!eglBindAPI(EGL_OPENGL_ES_API)) { set_error(error, error_size, "Cannot bind the GLES API"); goto fail; }
  EGLint context_attrs[] = { EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE };
  c->context = eglCreateContext(c->display, config, EGL_NO_CONTEXT, context_attrs);
  EGLint surface_attrs[] = { EGL_WIDTH, (EGLint)width, EGL_HEIGHT, (EGLint)height, EGL_NONE };
  c->surface = eglCreatePbufferSurface(c->display, config, surface_attrs);
  if (c->context == EGL_NO_CONTEXT || c->surface == EGL_NO_SURFACE || !eglMakeCurrent(c->display, c->surface, c->surface, c->context)) {
    set_error(error, error_size, "Cannot create a surfaceless GLES context"); goto fail;
  }
  gl_ext = (const char *)glGetString(GL_EXTENSIONS);
  if (!has_extension(gl_ext, "GL_OES_EGL_image")) { set_error(error, error_size, "GLES EGLImage texture import is unavailable"); goto fail; }
  c->program = create_program(error, error_size); if (!c->program) goto fail;
  c->position_at = glGetAttribLocation(c->program, "a_position");
  c->texcoord_at = glGetAttribLocation(c->program, "a_texcoord");
  c->sampler_at = glGetUniformLocation(c->program, "u_texture");
  c->opacity_at = glGetUniformLocation(c->program, "u_opacity");
  c->opaque_at = glGetUniformLocation(c->program, "u_opaque");
  if (has_extension(gl_ext, "GL_OES_EGL_image_external")) {
    c->yuv_program = create_yuv_program(error, error_size);
    if (!c->yuv_program) goto fail;
    c->yuv_position_at = glGetAttribLocation(c->yuv_program, "a_position");
    c->yuv_texcoord_at = glGetAttribLocation(c->yuv_program, "a_texcoord");
    c->yuv_sampler_at = glGetUniformLocation(c->yuv_program, "u_texture");
    c->yuv_opacity_at = glGetUniformLocation(c->yuv_program, "u_opacity");
    c->yuv_opaque_at = glGetUniformLocation(c->yuv_program, "u_opaque");
  }
  glGenFramebuffers(1, &c->framebuffer); glBindFramebuffer(GL_FRAMEBUFFER, c->framebuffer);
  /* One opaque black texel fills the capture mask. */
  {
    const GLubyte black[4] = {0, 0, 0, 255};
    glGenTextures(1, &c->mask_texture);
    glBindTexture(GL_TEXTURE_2D, c->mask_texture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 1, 1, 0, GL_RGBA,
                 GL_UNSIGNED_BYTE, black);
  }
  if (allocate_output_texture(c, error, error_size) != 0) goto fail;
  return c;
fail:
  tms_kms_gpu_compositor_destroy(c); return NULL;
}

void tms_kms_gpu_compositor_set_capture_mask(
    struct tms_kms_gpu_compositor *c, int32_t x, int32_t y,
    uint32_t width, uint32_t height) {
  if (!c) return;
  if (!width || !height) { c->mask_w = 0; c->mask_h = 0; return; }
  c->mask_x = x; c->mask_y = y;
  c->mask_w = width; c->mask_h = height;
}

int tms_kms_gpu_compositor_render(struct tms_kms_gpu_compositor *c,
    const struct tms_kms_capture *capture, struct tms_gpu_frame *output,
    char *error, size_t error_size) {
  if (!capture) {
    set_error(error, error_size, "KMS capture is missing"); return -1;
  }
  return tms_kms_gpu_compositor_render_layers(
      c, capture->response.width, capture->response.height, capture->planes,
      capture->response.plane_count, capture->fds, capture->response.fd_count,
      capture->response.monotonic_ns, output, error, error_size);
}

int tms_kms_gpu_compositor_render_layers(
    struct tms_kms_gpu_compositor *c, uint32_t source_width,
    uint32_t source_height, const struct tms_kms_plane *planes,
    uint32_t plane_count, const int *fds, uint32_t fd_count,
    uint64_t monotonic_ns, struct tms_gpu_frame *output, char *error,
    size_t error_size) {
  return tms_kms_gpu_compositor_render_layers_timestamped(
      c, source_width, source_height, planes, NULL, plane_count, fds,
      fd_count, monotonic_ns, output, error, error_size);
}

int tms_kms_gpu_compositor_render_layers_timestamped(
    struct tms_kms_gpu_compositor *c, uint32_t source_width,
    uint32_t source_height, const struct tms_kms_plane *planes,
    const uint64_t *plane_timestamps_ns, uint32_t plane_count,
    const int *fds, uint32_t fd_count, uint64_t monotonic_ns,
    struct tms_gpu_frame *output, char *error, size_t error_size) {
  if (!c || !output || !source_width || !source_height || source_width > 16384 ||
      source_height > 16384 || (plane_count && (!planes || !fds || !fd_count)) ||
      (!plane_count && fd_count) || plane_count > TMS_KMS_MAX_PLANES ||
      fd_count > TMS_KMS_MAX_FDS) {
    set_error(error, error_size, "GPU layer source dimensions or descriptors are invalid"); return -1;
  }
  uint32_t expected_fds = 0;
  for (uint32_t i = 0; i < plane_count; i++) {
    const struct tms_kms_plane *plane = &planes[i];
    const uint64_t src_right = (uint64_t)plane->src_x + plane->src_w;
    const uint64_t src_bottom = (uint64_t)plane->src_y + plane->src_h;
    if (!plane->width || !plane->height || plane->width > 16384 ||
        plane->height > 16384 || !plane->src_w || !plane->src_h ||
        src_right > ((uint64_t)plane->width << 16) ||
        src_bottom > ((uint64_t)plane->height << 16) || !plane->dst_w ||
        !plane->dst_h || !plane->format || !plane->fd_count ||
        plane->fd_count > 4 ||
        plane->fd_count > fd_count - expected_fds) {
      set_error(error, error_size, "GPU layer has invalid format, geometry or DMA-BUF count"); return -1;
    }
    expected_fds += plane->fd_count;
  }
  if (expected_fds != fd_count) {
    set_error(error, error_size, "GPU layer DMA-BUF descriptors are incomplete"); return -1;
  }
  for (uint32_t i = 0; i < fd_count; i++) {
    if (fds[i] < 0) {
      set_error(error, error_size, "GPU layer contains an invalid DMA-BUF descriptor"); return -1;
    }
  }
  memset(output, 0, sizeof(*output)); output->fd = -1;
  if (!eglMakeCurrent(c->display, c->surface, c->surface, c->context)) { set_error(error, error_size, "Cannot activate GLES context"); return -1; }
  if (allocate_output_texture(c, error, error_size) != 0) return -1;
  struct draw_plane order[TMS_KMS_MAX_PLANES];
  for (uint32_t i = 0; i < plane_count; i++) order[i] = (struct draw_plane){ i, planes[i].zpos };
  sort_planes(order, plane_count);
  glBindFramebuffer(GL_FRAMEBUFFER, c->framebuffer); glViewport(0, 0, c->width, c->height);
  glDisable(GL_BLEND); glClearColor(0, 0, 0, 1); glClear(GL_COLOR_BUFFER_BIT);
  for (uint32_t sorted = 0; sorted < plane_count; sorted++) {
    uint32_t index = order[sorted].index;
    // The fd slice is relative to each plane, so reset it per plane. Keeping
    // it outside this loop made the second/third plane read a later DMA-BUF.
    size_t first_fd = 0;
    for (uint32_t prior = 0; prior < index; prior++) first_fd += planes[prior].fd_count;
    const struct tms_kms_plane *p = &planes[index];
    const bool overlay = plane_timestamps_ns &&
        p->plane_type >= TMS_OVERLAY_PLANE_TYPE_BASE &&
        p->plane_type < TMS_OVERLAY_PLANE_TYPE_BASE + TMS_OVERLAY_LAYER_COUNT &&
        p->plane_id < TMS_OVERLAY_LAYER_COUNT;
    struct overlay_texture_cache *cache = overlay ? &c->overlays[p->plane_id] : NULL;
    const uint64_t plane_timestamp = plane_timestamps_ns ? plane_timestamps_ns[index] : 0;
    const bool cached = cache && cache->active && cache->texture &&
        cache->timestamp_ns == plane_timestamp && cache->width == p->width &&
        cache->height == p->height;
    bool opaque = false, external = false;
    EGLImageKHR image = EGL_NO_IMAGE_KHR;
    GLuint texture = 0;
    if (cached) {
      texture = cache->texture;
      p = &cache->plane;
    } else {
      image = import_plane(c, p, fds + first_fd, &opaque, &external,
                           error, error_size);
      const GLenum target = external ? GL_TEXTURE_EXTERNAL_OES : GL_TEXTURE_2D;
      if (image == EGL_NO_IMAGE_KHR) {
        if (!external && supported_rgb(p->format, &opaque))
          texture = copy_plane_to_texture(c, p, fds + first_fd, error, error_size);
        if (!texture) return -1;
      } else {
        glGenTextures(1, &texture); glBindTexture(target, texture);
        glTexParameteri(target, GL_TEXTURE_MIN_FILTER, GL_LINEAR); glTexParameteri(target, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(target, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE); glTexParameteri(target, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        c->image_target_texture(target, (GLeglImageOES)image);
        if (glGetError() != GL_NO_ERROR) {
          glDeleteTextures(1, &texture); c->destroy_image(c->display, image);
          image = EGL_NO_IMAGE_KHR; texture = 0;
          if (!external && supported_rgb(p->format, &opaque))
            texture = copy_plane_to_texture(c, p, fds + first_fd, error, error_size);
          else set_error(error, error_size, "GLES could not bind a KMS DMA-BUF texture");
          if (!texture) return -1;
        }
      }
      if (cache) {
        if (external) {
          glDeleteTextures(1, &texture); if (image != EGL_NO_IMAGE_KHR) c->destroy_image(c->display, image);
          set_error(error, error_size, "Browser overlay must use a single-plane RGB DMA-BUF"); return -1;
        }
        if (!c->overlay_framebuffer) glGenFramebuffers(1, &c->overlay_framebuffer);
        if (!cache->texture) glGenTextures(1, &cache->texture);
        glBindTexture(GL_TEXTURE_2D, cache->texture);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        if (cache->width != p->width || cache->height != p->height) {
          glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, p->width, p->height, 0,
                       GL_RGBA, GL_UNSIGNED_BYTE, NULL);
          cache->width = p->width;
          cache->height = p->height;
        }
        glBindFramebuffer(GL_FRAMEBUFFER, c->overlay_framebuffer);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                               GL_TEXTURE_2D, cache->texture, 0);
        if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
          glDeleteTextures(1, &texture); if (image != EGL_NO_IMAGE_KHR) c->destroy_image(c->display, image);
          set_error(error, error_size, "Browser overlay snapshot target is incomplete"); return -1;
        }
        glViewport(0, 0, p->width, p->height);
        glDisable(GL_BLEND);
        glClearColor(0, 0, 0, 0);
        glClear(GL_COLOR_BUFFER_BIT);
        const GLfloat snapshot_vertices[] = {
          -1.f, -1.f, 0.f, 1.f, 1.f, -1.f, 1.f, 1.f,
          -1.f, 1.f, 0.f, 0.f, 1.f, 1.f, 1.f, 0.f,
        };
        glUseProgram(c->program);
        glEnableVertexAttribArray((GLuint)c->position_at);
        glEnableVertexAttribArray((GLuint)c->texcoord_at);
        glVertexAttribPointer((GLuint)c->position_at, 2, GL_FLOAT, GL_FALSE,
                              4 * sizeof(GLfloat), snapshot_vertices);
        glVertexAttribPointer((GLuint)c->texcoord_at, 2, GL_FLOAT, GL_FALSE,
                              4 * sizeof(GLfloat), snapshot_vertices + 2);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, texture);
        glUniform1i(c->sampler_at, 0);
        glUniform1f(c->opacity_at, 1.f);
        glUniform1f(c->opaque_at, 0.f);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
        cache->plane = *p;
        cache->timestamp_ns = plane_timestamp;
        cache->active = true;
        glDeleteTextures(1, &texture);
        if (image != EGL_NO_IMAGE_KHR) c->destroy_image(c->display, image);
        texture = cache->texture;
        image = EGL_NO_IMAGE_KHR;
        opaque = false;
      }
    }
    glBindFramebuffer(GL_FRAMEBUFFER, c->framebuffer);
    glViewport(0, 0, c->width, c->height);
    if (!cached && !cache) {
      /* The non-overlay import remains live only until the GPU draw below. */
    }
    const double src_x = (double)p->src_x / 65536.0, src_y = (double)p->src_y / 65536.0;
    const double src_w = (double)p->src_w / 65536.0, src_h = (double)p->src_h / 65536.0;
    const float u0 = (float)(src_x / p->width), u1 = (float)((src_x + src_w) / p->width);
    const float v0 = (float)(src_y / p->height), v1 = (float)((src_y + src_h) / p->height);
    /* KMS destination coordinates are in the source CRTC's mode. Normalizing
       against the capture mode scales any active display into the requested
       1080p SDR output without reading pixels back to the CPU. */
    const float left = 2.f * p->dst_x / source_width - 1.f;
    const float right = 2.f * (p->dst_x + (int32_t)p->dst_w) / source_width - 1.f;
    const float bottom = 2.f * p->dst_y / source_height - 1.f;
    const float top = 2.f * (p->dst_y + (int32_t)p->dst_h) / source_height - 1.f;
    /* EGL DMA-BUF textures use the top scanline at v=0, while FBO row 0 is at
       NDC y=-1 (bottom). Map v0 to bottom and v1 to top so exported DMA-BUFs
       have top-left origin matching kTopLeft_GrSurfaceOrigin and FFmpeg. */
    const float corners[][4] = {{0,0,u0,v0},{1,0,u1,v0},{0,1,u0,v1},{1,1,u1,v1}};
    GLfloat vertices[16];
    for (size_t corner = 0; corner < 4; corner++) {
      float us = 0, vs = 0;
      if (!map_plane_uv(p->rotation, corners[corner][0], corners[corner][1], &us, &vs)) {
        glDeleteTextures(1, &texture); if (image != EGL_NO_IMAGE_KHR) c->destroy_image(c->display, image);
        set_error(error, error_size, "KMS plane uses an unsupported rotation/reflection property"); return -1;
      }
      vertices[corner * 4] = corner % 2 ? right : left;
      vertices[corner * 4 + 1] = corner < 2 ? bottom : top;
      vertices[corner * 4 + 2] = u0 + us * (u1 - u0);
      vertices[corner * 4 + 3] = v0 + vs * (v1 - v0);
    }
    const GLuint program = external ? c->yuv_program : c->program;
    const GLint position_at = external ? c->yuv_position_at : c->position_at;
    const GLint texcoord_at = external ? c->yuv_texcoord_at : c->texcoord_at;
    const GLint sampler_at = external ? c->yuv_sampler_at : c->sampler_at;
    const GLint opacity_at = external ? c->yuv_opacity_at : c->opacity_at;
    const GLint opaque_at = external ? c->yuv_opaque_at : c->opaque_at;
    if (!program) { glDeleteTextures(1, &texture); if (image != EGL_NO_IMAGE_KHR) c->destroy_image(c->display, image); set_error(error, error_size, "GLES external-image shader is unavailable for this YUV plane"); return -1; }
    glUseProgram(program);
    glEnableVertexAttribArray((GLuint)position_at); glEnableVertexAttribArray((GLuint)texcoord_at);
    glVertexAttribPointer((GLuint)position_at, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(GLfloat), vertices);
    glVertexAttribPointer((GLuint)texcoord_at, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(GLfloat), vertices + 2);
    glActiveTexture(GL_TEXTURE0); glUniform1i(sampler_at, 0);
    glBindTexture(external ? GL_TEXTURE_EXTERNAL_OES : GL_TEXTURE_2D, texture);
    glUniform1f(opacity_at, p->alpha_max ? (float)((double)p->alpha / p->alpha_max) : 1.f);
    glUniform1f(opaque_at, opaque ? 1.f : 0.f);
    if (!opaque) { glEnable(GL_BLEND); glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA); } else glDisable(GL_BLEND);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4); glDisable(GL_BLEND);
    if (!cache || !cache->active) {
      glDeleteTextures(1, &texture);
      if (image != EGL_NO_IMAGE_KHR) c->destroy_image(c->display, image);
    }
    first_fd = 0;
  }
  /* The capture mask hides this app's own window from the composed frame.
     Without it a live preview of the screen contains itself and the stream
     shows TMS inside TMS. Drawn last, in captured-frame pixels. */
  if (c->mask_w && c->mask_h) {
    const float left =
        2.f * (float)c->mask_x / (float)source_width - 1.f;
    const float right =
        2.f * (float)(c->mask_x + (int32_t)c->mask_w) /
            (float)source_width - 1.f;
    const float bottom =
        2.f * (float)c->mask_y / (float)source_height - 1.f;
    const float top =
        2.f * (float)(c->mask_y + (int32_t)c->mask_h) /
            (float)source_height - 1.f;
    const GLfloat vertices[] = {
        left, bottom, 0.f, 0.f, right, bottom, 0.f, 0.f,
        left, top,    0.f, 0.f, right, top,    0.f, 0.f,
    };
    if (c->program) {
      glBindFramebuffer(GL_FRAMEBUFFER, c->framebuffer);
      glViewport(0, 0, c->width, c->height);
      glUseProgram(c->program);
      glEnableVertexAttribArray((GLuint)c->position_at);
      glEnableVertexAttribArray((GLuint)c->texcoord_at);
      glVertexAttribPointer((GLuint)c->position_at, 2, GL_FLOAT, GL_FALSE,
                            4 * sizeof(GLfloat), vertices);
      glVertexAttribPointer((GLuint)c->texcoord_at, 2, GL_FLOAT, GL_FALSE,
                            4 * sizeof(GLfloat), vertices + 2);
      glActiveTexture(GL_TEXTURE0);
      glBindTexture(GL_TEXTURE_2D, c->mask_texture);
      glUniform1i(c->sampler_at, 0);
      glUniform1f(c->opacity_at, 1.f);
      glUniform1f(c->opaque_at, 0.f);
      glDisable(GL_BLEND);
      glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    }
  }
  /* One GPU completion fence per composed frame is enough. Waiting after
     every plane serializes independent draws and limits capture throughput. */
  glFinish();
  EGLint image_attrs[] = { EGL_IMAGE_PRESERVED_KHR, EGL_TRUE, EGL_NONE };
  EGLImageKHR composed = c->create_image(c->display, c->context, EGL_GL_TEXTURE_2D_KHR,
      (EGLClientBuffer)(uintptr_t)c->output_texture, image_attrs);
  if (composed == EGL_NO_IMAGE_KHR) { set_error(error, error_size, "Cannot expose the GPU-composited texture as a DMA-BUF"); return -1; }
  int fourcc = 0, exported_plane_count = 0; EGLuint64KHR modifier = 0;
  int export_fds[4] = {-1,-1,-1,-1}; EGLint pitches[4] = {0}, offsets[4] = {0};
  int ok = c->export_query(c->display, composed, &fourcc, &exported_plane_count, &modifier) && exported_plane_count == 1 &&
      c->export_image(c->display, composed, export_fds, pitches, offsets);
  c->destroy_image(c->display, composed);
  if (!ok || export_fds[0] < 0 || pitches[0] <= 0) {
    for (size_t i = 0; i < 4; i++) if (export_fds[i] >= 0) close(export_fds[i]);
    set_error(error, error_size, "EGL could not export the composed GPU texture as a single-plane DMA-BUF"); return -1;
  }
  output->fd = export_fds[0]; output->width = c->width; output->height = c->height;
  output->fourcc = (uint32_t)fourcc; output->pitch = (uint32_t)pitches[0];
  output->offset = (uint32_t)offsets[0]; output->modifier = modifier;
  output->monotonic_ns = monotonic_ns;
  return 0;
}

void tms_gpu_frame_close(struct tms_gpu_frame *frame) {
  if (!frame) return;
  if (frame->fd >= 0) close(frame->fd);
  memset(frame, 0, sizeof(*frame)); frame->fd = -1;
}

void tms_kms_gpu_compositor_destroy(struct tms_kms_gpu_compositor *c) {
  if (!c) return;
  tms_kms_vulkan_copy_destroy(c->vulkan_copy);
  if (c->display != EGL_NO_DISPLAY && c->context != EGL_NO_CONTEXT && c->surface != EGL_NO_SURFACE)
    eglMakeCurrent(c->display, c->surface, c->surface, c->context);
  for (size_t i = 0; i < TMS_OVERLAY_LAYER_COUNT; i++) {
    if (c->overlays[i].texture) glDeleteTextures(1, &c->overlays[i].texture);
  }
  if (c->overlay_framebuffer) glDeleteFramebuffers(1, &c->overlay_framebuffer);
  if (c->framebuffer) glDeleteFramebuffers(1, &c->framebuffer);
  if (c->mask_texture) glDeleteTextures(1, &c->mask_texture);
  if (c->output_texture) glDeleteTextures(1, &c->output_texture);
  if (c->program) glDeleteProgram(c->program);
  if (c->yuv_program) glDeleteProgram(c->yuv_program);
  if (c->display != EGL_NO_DISPLAY) {
    eglMakeCurrent(c->display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    if (c->surface != EGL_NO_SURFACE) eglDestroySurface(c->display, c->surface);
    if (c->context != EGL_NO_CONTEXT) eglDestroyContext(c->display, c->context);
    eglTerminate(c->display);
  }
  free(c);
}
