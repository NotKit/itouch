// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 TheKit <thekit@disroot.org>
// Can this EGL (libhybris over the vendor's) sample a raw dma-buf? Allocates one from a dma-heap,
// fills a pattern, imports it with EGL_EXT_image_dma_buf_import, draws it into an FBO and
// reads the pixels back.   dmabuf-egl-test [/dev/dma_heap/NAME] [W H]
#define _GNU_SOURCE
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES2/gl2.h>
#include <GLES2/gl2ext.h>
#include <fcntl.h>
#include <linux/dma-buf.h>
#include <linux/dma-heap.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

#define FOURCC(a, b, c, d) ((uint32_t)(a) | ((uint32_t)(b) << 8) | ((uint32_t)(c) << 16) | ((uint32_t)(d) << 24))
#define DRM_FORMAT_ABGR8888 FOURCC('A', 'B', '2', '4')  // bytes R, G, B, A
#define DRM_FORMAT_XBGR8888 FOURCC('X', 'B', '2', '4')

static uint32_t pattern(int x, int y) {  // RGBA bytes as a little-endian word
  return (uint32_t)(x & 0xff) | (uint32_t)(y & 0xff) << 8 | (uint32_t)((x ^ y) & 0xff) << 16 | 0xffu << 24;
}

static GLuint shader(GLenum type, const char* src) {
  GLuint s = glCreateShader(type);
  glShaderSource(s, 1, &src, NULL);
  glCompileShader(s);
  GLint ok;
  glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
  if (!ok) {
    char log[512];
    glGetShaderInfoLog(s, sizeof log, NULL, log);
    fprintf(stderr, "shader: %s\n", log);
    exit(1);
  }
  return s;
}

#define EGL_NATIVE_BUFFER_HYBRIS 0x3140
typedef EGLBoolean (*CreateNB)(EGLint, EGLint, EGLint, EGLint, EGLint*, EGLClientBuffer*);
typedef EGLBoolean (*InfoNB)(EGLClientBuffer, int*, int*);
typedef EGLBoolean (*SerializeNB)(EGLClientBuffer, int*, int*);

// libhybris' libui compat layer (Android's GraphicBuffer, through the system's allocator).
#include <dlfcn.h>
struct graphic_buffer;
static struct graphic_buffer* (*graphic_buffer_new_sized)(uint32_t w, uint32_t h, int32_t format, uint32_t usage);
static void* (*graphic_buffer_get_native_buffer)(struct graphic_buffer* b);
static uint32_t (*graphic_buffer_get_stride)(struct graphic_buffer* b);
typedef struct { int version, numFds, numInts, data[]; } native_handle_t;
#define ANWB_HANDLE_OFFSET 96  // ANativeWindowBuffer.handle on 64-bit Android 10+

int main(int argc, char** argv) {
  const char* heap = argc > 1 ? argv[1] : "/dev/dma_heap/system";
  int w = argc > 3 ? atoi(argv[2]) : 1170, h = argc > 3 ? atoi(argv[3]) : 2532;
  int stride = (w * 4 + 255) & ~255;  // 256-byte rows, as gpu-host lays linear textures out

  const int gralloc = !strncmp(heap, "gralloc", 7);
  EGLClientBuffer nb = NULL;
  EGLDisplay dpy0 = eglGetDisplay(EGL_DEFAULT_DISPLAY);
  eglInitialize(dpy0, NULL, NULL);
  int buf = -1;
  struct dma_heap_allocation_data a = {0};
  if (gralloc && strstr(heap, "ui")) {
    void* ui = dlopen("libui.so.1", RTLD_NOW);
    if (!ui) { fprintf(stderr, "%s\n", dlerror()); return 1; }
    *(void**)&graphic_buffer_new_sized = dlsym(ui, "graphic_buffer_new_sized");
    *(void**)&graphic_buffer_get_native_buffer = dlsym(ui, "graphic_buffer_get_native_buffer");
    *(void**)&graphic_buffer_get_stride = dlsym(ui, "graphic_buffer_get_stride");
    uint32_t usage = 0x100 | (strstr(heap, "hw") ? 0 : 0x22);
    struct graphic_buffer* gb = graphic_buffer_new_sized(w, h, 1, usage);
    if (!gb) { fprintf(stderr, "graphic_buffer_new_sized failed\n"); return 1; }
    nb = graphic_buffer_get_native_buffer(gb);
    const native_handle_t* nh = *(const native_handle_t**)((char*)nb + ANWB_HANDLE_OFFSET);
    int st = (int)graphic_buffer_get_stride(gb);
    printf("libui buffer: usage %#x stride %d px (anwb says %d), %d fds, %d ints:", usage, st,
           *(int*)((char*)nb + 64), nh->numFds, nh->numInts);
    for (int i = 0; i < nh->numFds + nh->numInts && i < 30; i++) printf(" %d", nh->data[i]);
    printf("\n");
    buf = nh->data[0];
    stride = st * 4;
    a.len = (uint64_t)lseek(buf, 0, SEEK_END);
    lseek(buf, 0, SEEK_SET);
  } else if (gralloc) {
    // usage: GRALLOC_USAGE_HW_TEXTURE, plus SW_*_RARELY for a linear layout unless "gralloc-hw"
    EGLint usage = 0x100 | (strcmp(heap, "gralloc-hw") ? 0x22 : 0), st = 0;
    CreateNB create = (CreateNB)eglGetProcAddress("eglHybrisCreateNativeBuffer");
    InfoNB info = (InfoNB)eglGetProcAddress("eglHybrisGetNativeBufferInfo");
    SerializeNB ser = (SerializeNB)eglGetProcAddress("eglHybrisSerializeNativeBuffer");
    if (!create || !create(w, h, usage, 1 /* RGBA_8888 */, &st, &nb)) { fprintf(stderr, "eglHybrisCreateNativeBuffer failed\n"); return 1; }
    int ni = 0, nf = 0;
    info(nb, &ni, &nf);
    int ints[128], fds[8];
    ser(nb, ints, fds);
    printf("gralloc buffer: usage %#x stride %d px, %d fds, %d ints:", usage, st, nf, ni);
    for (int i = 0; i < ni && i < 24; i++) printf(" %d", ints[i]);
    printf("\n");
    buf = fds[0];
    stride = st * 4;
    a.len = (uint64_t)lseek(buf, 0, SEEK_END);
    lseek(buf, 0, SEEK_SET);
  }
  int hfd = gralloc ? -1 : open(heap, O_RDONLY | O_CLOEXEC);
  if (!gralloc) {
    if (hfd < 0) { perror(heap); return 1; }
    a.len = (uint64_t)stride * h;
    a.fd_flags = O_RDWR | O_CLOEXEC;
    if (ioctl(hfd, DMA_HEAP_IOCTL_ALLOC, &a)) { perror("DMA_HEAP_IOCTL_ALLOC"); return 1; }
    buf = (int)a.fd;
  }
  uint8_t* map = mmap(NULL, a.len, PROT_READ | PROT_WRITE, MAP_SHARED, buf, 0);
  if (map == MAP_FAILED) { perror("mmap"); return 1; }
  struct dma_buf_sync sync = {.flags = DMA_BUF_SYNC_START | DMA_BUF_SYNC_WRITE};
  ioctl(buf, DMA_BUF_IOCTL_SYNC, &sync);
  for (int y = 0; y < h; y++)
    for (int x = 0; x < w; x++) ((uint32_t*)(map + (size_t)y * stride))[x] = pattern(x, y);
  sync.flags = DMA_BUF_SYNC_END | DMA_BUF_SYNC_WRITE;
  ioctl(buf, DMA_BUF_IOCTL_SYNC, &sync);
  printf("dma-buf: %s, %dx%d stride %d, %llu bytes\n", heap, w, h, stride, (unsigned long long)a.len);

  EGLDisplay dpy = eglGetDisplay(EGL_DEFAULT_DISPLAY);
  EGLint maj, min;
  if (!eglInitialize(dpy, &maj, &min)) { fprintf(stderr, "eglInitialize: %#x\n", eglGetError()); return 1; }
  const char* ext = eglQueryString(dpy, EGL_EXTENSIONS);
  printf("EGL %d.%d %s\n  dma_buf_import: %s, modifiers: %s, surfaceless: %s, image_base: %s\n", maj, min,
         eglQueryString(dpy, EGL_VENDOR), strstr(ext, "EGL_EXT_image_dma_buf_import ") ? "yes" : "no",
         strstr(ext, "EGL_EXT_image_dma_buf_import_modifiers") ? "yes" : "no",
         strstr(ext, "EGL_KHR_surfaceless_context") ? "yes" : "no", strstr(ext, "EGL_KHR_image_base") ? "yes" : "no");
  if (getenv("SHOW_EXT")) printf("  %s\n", ext);

  eglBindAPI(EGL_OPENGL_ES_API);
  EGLint cfg_attr[] = {EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT, EGL_SURFACE_TYPE, EGL_PBUFFER_BIT,
                       EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_NONE};
  EGLConfig cfg;
  EGLint n = 0;
  eglChooseConfig(dpy, cfg_attr, &cfg, 1, &n);
  EGLint ctx_attr[] = {EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE};
  EGLContext ctx = eglCreateContext(dpy, n ? cfg : EGL_NO_CONFIG_KHR, EGL_NO_CONTEXT, ctx_attr);
  EGLint pb_attr[] = {EGL_WIDTH, 16, EGL_HEIGHT, 16, EGL_NONE};
  EGLSurface pb = n ? eglCreatePbufferSurface(dpy, cfg, pb_attr) : EGL_NO_SURFACE;
  if (!ctx || !eglMakeCurrent(dpy, pb, pb, ctx)) {
    fprintf(stderr, "context: %#x (configs %d, pbuffer %p)\n", eglGetError(), n, pb);
    return 1;
  }
  printf("GL: %s / %s\n", glGetString(GL_RENDERER), glGetString(GL_VERSION));

  EGLint img_attr[] = {EGL_WIDTH, w, EGL_HEIGHT, h, EGL_LINUX_DRM_FOURCC_EXT, (EGLint)DRM_FORMAT_XBGR8888,
                       EGL_DMA_BUF_PLANE0_FD_EXT, buf, EGL_DMA_BUF_PLANE0_OFFSET_EXT, 0,
                       EGL_DMA_BUF_PLANE0_PITCH_EXT, stride, EGL_NONE};
  PFNEGLCREATEIMAGEKHRPROC eglCreateImageKHR = (PFNEGLCREATEIMAGEKHRPROC)eglGetProcAddress("eglCreateImageKHR");
  PFNGLEGLIMAGETARGETTEXTURE2DOESPROC glEGLImageTargetTexture2DOES =
      (PFNGLEGLIMAGETARGETTEXTURE2DOESPROC)eglGetProcAddress("glEGLImageTargetTexture2DOES");
  EGLImageKHR img = gralloc ? eglCreateImageKHR(dpy, EGL_NO_CONTEXT, EGL_NATIVE_BUFFER_HYBRIS, nb, NULL)
                            : eglCreateImageKHR(dpy, EGL_NO_CONTEXT, EGL_LINUX_DMA_BUF_EXT, NULL, img_attr);
  if (img == EGL_NO_IMAGE_KHR) {
    fprintf(stderr, "eglCreateImageKHR(EGL_LINUX_DMA_BUF_EXT): %#x\n", eglGetError());
    return 2;
  }
  printf("EGLImage: ok\n");
  GLuint src;
  glGenTextures(1, &src);
  glBindTexture(GL_TEXTURE_EXTERNAL_OES, src);
  glTexParameteri(GL_TEXTURE_EXTERNAL_OES, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
  glTexParameteri(GL_TEXTURE_EXTERNAL_OES, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
  glEGLImageTargetTexture2DOES(GL_TEXTURE_EXTERNAL_OES, img);
  if (glGetError()) { fprintf(stderr, "glEGLImageTargetTexture2DOES failed\n"); return 3; }

  // Draw it 1:1 into an RGBA texture of an FBO, then read that back.
  GLuint dst, fbo;
  glGenTextures(1, &dst);
  glBindTexture(GL_TEXTURE_2D, dst);
  glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
  glGenFramebuffers(1, &fbo);
  glBindFramebuffer(GL_FRAMEBUFFER, fbo);
  glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, dst, 0);
  GLuint prog = glCreateProgram();
  glAttachShader(prog, shader(GL_VERTEX_SHADER,
      "attribute vec2 p; varying vec2 t; void main() { t = p * 0.5 + 0.5; gl_Position = vec4(p, 0.0, 1.0); }"));
  glAttachShader(prog, shader(GL_FRAGMENT_SHADER,
      "#extension GL_OES_EGL_image_external : require\nprecision mediump float; varying vec2 t;"
      "uniform samplerExternalOES s; void main() { gl_FragColor = texture2D(s, t); }"));
  glBindAttribLocation(prog, 0, "p");
  glLinkProgram(prog);
  glUseProgram(prog);
  static const float quad[] = {-1, -1, 1, -1, -1, 1, 1, 1};
  glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, quad);
  glEnableVertexAttribArray(0);
  glViewport(0, 0, w, h);
  glBindTexture(GL_TEXTURE_EXTERNAL_OES, src);
  glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
  uint32_t* px = malloc((size_t)w * h * 4);
  glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, px);
  // Texture row 0 is the buffer's first row; the FBO's row 0 is its bottom: t.y = 0 there.
  int bad = 0, first = -1;
  for (int y = 0; y < h; y++)
    for (int x = 0; x < w; x++)
      if (px[(size_t)y * w + x] != pattern(x, y)) { if (first < 0) first = y * w + x; bad++; }
  if (bad) {
    int x = first % w, y = first / w;
    printf("readback: %d of %d pixels differ; first (%d,%d): got %08x want %08x\n", bad, w * h, x, y,
           px[first], pattern(x, y));
  } else {
    printf("readback: all %d pixels match: the GPU sampled the dma-buf directly\n", w * h);
  }
  return bad ? 4 : 0;
}
