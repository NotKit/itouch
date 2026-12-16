// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 TheKit <thekit@disroot.org>
//
// The phone's cameras for iOS: iDroid's camera link (its app's CameraLink.java) over Android's
// Camera2 NDK, reached through libhybris. ikernel connects the guest's cameracaptured to
// <root>/../camera.sock and sends the stream byte (5 back, 6 back ultra wide, 7 front); this
// answers with the preview and still sizes, then frames: [tag u8][timestamp i64][NV12]. Each
// byte 1 the guest writes asks for a still.
//
//   ikcamerad SOCKET     serve the link
//   ikcamerad --caps     print the lenses for `fwprep camera` (iDroid's camera-capabilities.json)
//
// Lens choice differs from the app's in one way: a physical camera is preferred to a logical one
// of the same facing (on the OnePlus 11 a logical camera's captures fail), and the ultra wide is
// the physical back camera with the shortest focal length; only without one is it the back
// camera at its widest zoom ratio, as in iDroid. IKCAMERA_BACK / _WIDE / _FRONT name an id.
#define _GNU_SOURCE
#include <errno.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

// libhybris (DT_NEEDED, so that its static TLS is set up at start).
extern void *android_dlopen(const char *name, int flags);
extern void *android_dlsym(void *handle, const char *name);

// ---- The Camera2 and media NDK, as much as is used (values from the NDK's headers) ----

typedef struct ACameraManager ACameraManager;
typedef struct ACameraDevice ACameraDevice;
typedef struct ACameraMetadata ACameraMetadata;
typedef struct ACaptureRequest ACaptureRequest;
typedef struct ACameraCaptureSession ACameraCaptureSession;
typedef struct ACaptureSessionOutput ACaptureSessionOutput;
typedef struct ACaptureSessionOutputContainer ACaptureSessionOutputContainer;
typedef struct ACameraOutputTarget ACameraOutputTarget;
typedef struct AImageReader AImageReader;
typedef struct AImage AImage;
typedef struct ANativeWindow ANativeWindow;

typedef struct { int numCameras; const char **cameraIds; } ACameraIdList;
typedef struct {
  uint32_t tag;
  uint8_t type;
  uint32_t count;
  union { const uint8_t *u8; const int32_t *i32; const float *f; const void *p; } data;
} ACameraMetadata_const_entry;
typedef struct {
  void *context;
  void (*onDisconnected)(void *, ACameraDevice *);
  void (*onError)(void *, ACameraDevice *, int);
} ACameraDevice_StateCallbacks;
typedef struct {
  void *context;
  void (*onClosed)(void *, ACameraCaptureSession *);
  void (*onReady)(void *, ACameraCaptureSession *);
  void (*onActive)(void *, ACameraCaptureSession *);
} ACameraCaptureSession_stateCallbacks;
typedef struct {
  void *context;
  void (*onCaptureStarted)(void *, ACameraCaptureSession *, const ACaptureRequest *, int64_t);
  void (*onCaptureProgressed)(void *, ACameraCaptureSession *, ACaptureRequest *, const ACameraMetadata *);
  void (*onCaptureCompleted)(void *, ACameraCaptureSession *, ACaptureRequest *, const ACameraMetadata *);
  void (*onCaptureFailed)(void *, ACameraCaptureSession *, ACaptureRequest *, void *);
  void (*onCaptureSequenceCompleted)(void *, ACameraCaptureSession *, int, int64_t);
  void (*onCaptureSequenceAborted)(void *, ACameraCaptureSession *, int);
  void (*onCaptureBufferLost)(void *, ACameraCaptureSession *, ACaptureRequest *, ANativeWindow *, int64_t);
} ACameraCaptureSession_captureCallbacks;
typedef struct {
  void *context;
  void (*onImageAvailable)(void *, AImageReader *);
} AImageReader_ImageListener;

enum {
  LENS_FACING = 0x80005,
  SENSOR_ORIENTATION = 0xe000e,
  REQUEST_AVAILABLE_CAPABILITIES = 0xc000c,
  LENS_INFO_AVAILABLE_FOCAL_LENGTHS = 0x90002,
  LENS_INFO_AVAILABLE_APERTURES = 0x90000,
  LENS_INFO_MINIMUM_FOCUS_DISTANCE = 0x90005,
  SENSOR_INFO_PHYSICAL_SIZE = 0xf0005,
  SENSOR_INFO_PIXEL_ARRAY_SIZE = 0xf0006,
  CONTROL_ZOOM_RATIO_RANGE = 0x1002e,
  CONTROL_ZOOM_RATIO = 0x1002f,
  SCALER_AVAILABLE_ROTATE_AND_CROP_MODES = 0xd0010,
  SCALER_ROTATE_AND_CROP = 0xd0011,
  SCALER_AVAILABLE_STREAM_CONFIGURATIONS = 0xd000a,
  CAP_BURST_CAPTURE = 6,
  CAP_LOGICAL_MULTI_CAMERA = 11,
  FACING_FRONT = 0,
  FACING_BACK = 1,
  TEMPLATE_PREVIEW = 1,
  TEMPLATE_STILL_CAPTURE = 2,
  FORMAT_YUV_420_888 = 0x23,
};

#define NDK_FUNCS(X)                                                                              \
  X(cam, ACameraManager *, ACameraManager_create, (void))                                         \
  X(cam, int, ACameraManager_getCameraIdList, (ACameraManager *, ACameraIdList **))               \
  X(cam, void, ACameraManager_deleteCameraIdList, (ACameraIdList *))                              \
  X(cam, int, ACameraManager_getCameraCharacteristics, (ACameraManager *, const char *, ACameraMetadata **)) \
  X(cam, int, ACameraManager_openCamera, (ACameraManager *, const char *, ACameraDevice_StateCallbacks *, ACameraDevice **)) \
  X(cam, int, ACameraMetadata_getConstEntry, (const ACameraMetadata *, uint32_t, ACameraMetadata_const_entry *)) \
  X(cam, void, ACameraMetadata_free, (ACameraMetadata *))                                         \
  X(cam, int, ACameraDevice_close, (ACameraDevice *))                                             \
  X(cam, int, ACameraDevice_createCaptureSession, (ACameraDevice *, const ACaptureSessionOutputContainer *, const ACameraCaptureSession_stateCallbacks *, ACameraCaptureSession **)) \
  X(cam, int, ACameraDevice_createCaptureRequest, (const ACameraDevice *, int, ACaptureRequest **)) \
  X(cam, int, ACaptureSessionOutputContainer_create, (ACaptureSessionOutputContainer **))         \
  X(cam, void, ACaptureSessionOutputContainer_free, (ACaptureSessionOutputContainer *))           \
  X(cam, int, ACaptureSessionOutputContainer_add, (ACaptureSessionOutputContainer *, const ACaptureSessionOutput *)) \
  X(cam, int, ACaptureSessionOutput_create, (ANativeWindow *, ACaptureSessionOutput **))          \
  X(cam, void, ACaptureSessionOutput_free, (ACaptureSessionOutput *))                             \
  X(cam, int, ACameraOutputTarget_create, (ANativeWindow *, ACameraOutputTarget **))              \
  X(cam, void, ACameraOutputTarget_free, (ACameraOutputTarget *))                                 \
  X(cam, int, ACaptureRequest_addTarget, (ACaptureRequest *, const ACameraOutputTarget *))        \
  X(cam, int, ACaptureRequest_setEntry_u8, (ACaptureRequest *, uint32_t, uint32_t, const uint8_t *)) \
  X(cam, int, ACaptureRequest_setEntry_float, (ACaptureRequest *, uint32_t, uint32_t, const float *)) \
  X(cam, void, ACaptureRequest_free, (ACaptureRequest *))                                         \
  X(cam, int, ACameraCaptureSession_setRepeatingRequest, (ACameraCaptureSession *, ACameraCaptureSession_captureCallbacks *, int, ACaptureRequest **, int *)) \
  X(cam, int, ACameraCaptureSession_capture, (ACameraCaptureSession *, ACameraCaptureSession_captureCallbacks *, int, ACaptureRequest **, int *)) \
  X(cam, void, ACameraCaptureSession_close, (ACameraCaptureSession *))                            \
  X(media, int, AImageReader_new, (int32_t, int32_t, int32_t, int32_t, AImageReader **))          \
  X(media, void, AImageReader_delete, (AImageReader *))                                           \
  X(media, int, AImageReader_getWindow, (AImageReader *, ANativeWindow **))                       \
  X(media, int, AImageReader_setImageListener, (AImageReader *, AImageReader_ImageListener *))    \
  X(media, int, AImageReader_acquireLatestImage, (AImageReader *, AImage **))                     \
  X(media, int, AImageReader_acquireNextImage, (AImageReader *, AImage **))                       \
  X(media, void, AImage_delete, (AImage *))                                                       \
  X(media, int, AImage_getTimestamp, (const AImage *, int64_t *))                                 \
  X(media, int, AImage_getPlaneData, (const AImage *, int, uint8_t **, int *))                    \
  X(media, int, AImage_getPlaneRowStride, (const AImage *, int, int32_t *))                       \
  X(media, int, AImage_getPlanePixelStride, (const AImage *, int, int32_t *))

#define DECLARE(lib, ret, name, args) static ret(*name) args;
NDK_FUNCS(DECLARE)

static void say(const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  fputs("ikcamerad: ", stderr);
  vfprintf(stderr, fmt, ap);
  fputc('\n', stderr);
  va_end(ap);
}

static bool load_ndk(void) {
  void *cam = android_dlopen("libcamera2ndk.so", 1 /* RTLD_LAZY */);
  void *media = android_dlopen("libmediandk.so", 1);
  if (!cam || !media) {
    say("no libcamera2ndk.so or libmediandk.so");
    return false;
  }
  bool ok = true;
#define LOAD(lib, ret, name, args)                                \
  if (!(name = (ret(*) args)android_dlsym(lib, #name))) {          \
    say("missing %s", #name);                                     \
    ok = false;                                                    \
  }
  NDK_FUNCS(LOAD)
#undef LOAD
  // The HAL dequeues our buffers by calling back into this process: it needs binder threads.
  void *binder = android_dlopen("libbinder_ndk.so", 1);
  void (*set_max)(uint32_t) = binder ? android_dlsym(binder, "ABinderProcess_setThreadPoolMaxThreadCount") : NULL;
  void (*start)(void) = binder ? android_dlsym(binder, "ABinderProcess_startThreadPool") : NULL;
  if (set_max) set_max(4);
  if (start) start();
  else say("no binder thread pool");
  return ok;
}

// ---- Lenses ----

typedef struct { int w, h; } Size;

typedef struct {
  char id[32];
  int facing;
  bool logical, burst;
  Size sizes[128];
  int nsizes;
  float focal, aperture, min_focus, zoom_min;  // < 0: unknown
  double pixel_size;                           // µm, < 0: unknown
  int orientation;
  uint8_t rotate_modes[8];
  int nrotate;  // -1: no ROTATE_AND_CROP
} Lens;

static ACameraManager *g_manager;

static bool entry(const ACameraMetadata *m, uint32_t tag, ACameraMetadata_const_entry *e) {
  return ACameraMetadata_getConstEntry(m, tag, e) == 0 && e->count > 0;
}

static bool read_lens(const char *id, Lens *l) {
  ACameraMetadata *m = NULL;
  if (ACameraManager_getCameraCharacteristics(g_manager, id, &m) != 0 || !m) return false;
  memset(l, 0, sizeof(*l));
  snprintf(l->id, sizeof(l->id), "%s", id);
  ACameraMetadata_const_entry e;
  l->facing = entry(m, LENS_FACING, &e) ? e.data.u8[0] : -1;
  if (entry(m, REQUEST_AVAILABLE_CAPABILITIES, &e))
    for (uint32_t i = 0; i < e.count; i++) {
      l->burst |= e.data.u8[i] == CAP_BURST_CAPTURE;
      l->logical |= e.data.u8[i] == CAP_LOGICAL_MULTI_CAMERA;
    }
  if (entry(m, SCALER_AVAILABLE_STREAM_CONFIGURATIONS, &e))
    for (uint32_t i = 0; i + 3 < e.count && l->nsizes < 128; i += 4)
      if (e.data.i32[i] == FORMAT_YUV_420_888 && e.data.i32[i + 3] == 0)
        l->sizes[l->nsizes++] = (Size){e.data.i32[i + 1], e.data.i32[i + 2]};
  l->focal = entry(m, LENS_INFO_AVAILABLE_FOCAL_LENGTHS, &e) ? e.data.f[0] : -1;
  l->aperture = entry(m, LENS_INFO_AVAILABLE_APERTURES, &e) ? e.data.f[0] : -1;
  l->min_focus = entry(m, LENS_INFO_MINIMUM_FOCUS_DISTANCE, &e) ? e.data.f[0] : -1;
  l->zoom_min = entry(m, CONTROL_ZOOM_RATIO_RANGE, &e) && e.count >= 2 ? e.data.f[0] : -1;
  l->pixel_size = -1;
  ACameraMetadata_const_entry px;
  if (entry(m, SENSOR_INFO_PHYSICAL_SIZE, &e) && entry(m, SENSOR_INFO_PIXEL_ARRAY_SIZE, &px) &&
      px.data.i32[0] > 0)
    l->pixel_size = 1000.0 * e.data.f[0] / px.data.i32[0];
  l->orientation = entry(m, SENSOR_ORIENTATION, &e) ? e.data.i32[0] : 0;
  l->nrotate = -1;
  if (entry(m, SCALER_AVAILABLE_ROTATE_AND_CROP_MODES, &e)) {
    l->nrotate = 0;
    for (uint32_t i = 0; i < e.count && l->nrotate < 8; i++) l->rotate_modes[l->nrotate++] = e.data.u8[i];
  }
  ACameraMetadata_free(m);
  return true;
}

// iDroid's CameraLink.selectSize: the most pixels surviving the guest sensor's 4:3 crop.
static Size select_size(const Lens *l, int max_long, int max_short) {
  Size best = {0, 0};
  long best_usable = 0, best_area = 0;
  for (int i = 0; i < l->nsizes; i++) {
    int w = l->sizes[i].w, h = l->sizes[i].h;
    long lo = w > h ? w : h, sh = w > h ? h : w, area = (long)w * h;
    if (((w | h) & 1) || lo > max_long || sh > max_short) continue;
    long a = lo < sh * 4 / 3 ? lo : sh * 4 / 3, b = sh < lo * 3 / 4 ? sh : lo * 3 / 4;
    long usable = a * b;
    if (usable > best_usable || (usable == best_usable && area < best_area)) {
      best = l->sizes[i];
      best_usable = usable;
      best_area = area;
    }
  }
  return best;
}

static Size smallest_size(const Lens *l, int max_long, int max_short) {
  Size best = {0, 0};
  for (int i = 0; i < l->nsizes; i++) {
    int w = l->sizes[i].w, h = l->sizes[i].h;
    int lo = w > h ? w : h, sh = w > h ? h : w;
    if (((w | h) & 1) || lo > max_long || sh > max_short) continue;
    if (!best.w || (long)w * h < (long)best.w * best.h) best = l->sizes[i];
  }
  return best;
}

// Camera2 PREVIEW pairs with a maximum-size YUV stream only up to the display and 1080p; every
// phone iTouch runs on is at least that, so 1080p bounds it.
static Size preview_size(const Lens *l) { return select_size(l, 1920, 1080); }

// The app's rule for 8 GB phones: a 12 MP still stream next to the preview spikes memory into
// the low-memory killer, so stills reuse the preview there.
static bool constrained_memory(void) {
  FILE *f = fopen("/proc/meminfo", "r");
  long kb = 0;
  if (f) {
    if (fscanf(f, "MemTotal: %ld kB", &kb) != 1) kb = 0;
    fclose(f);
  }
  return kb > 0 && kb <= 9L * 1024 * 1024;
}

static Size still_size(const Lens *l) {
  if (constrained_memory()) {
    Size p = preview_size(l);
    return p.w ? p : smallest_size(l, 4096, 3072);
  }
  return l->burst ? select_size(l, 4096, 3072) : preview_size(l);
}

typedef struct {
  Lens lens;
  float zoom;  // CONTROL_ZOOM_RATIO for its requests, or 0
} Choice;

static bool usable(const Lens *l) { return l->nsizes && still_size(l).w; }

// The lens the guest's stream byte asks for (5 back, 6 back ultra wide, 7 front).
static bool choose(int mode, Choice *out) {
  const char *pinned = getenv(mode == 5 ? "IKCAMERA_BACK" : mode == 6 ? "IKCAMERA_WIDE" : "IKCAMERA_FRONT");
  int facing = mode == 7 ? FACING_FRONT : FACING_BACK;
  ACameraIdList *ids = NULL;
  if (ACameraManager_getCameraIdList(g_manager, &ids) != 0 || !ids) return false;
  static Lens all[16];
  int n = 0;
  for (int i = 0; i < ids->numCameras && n < 16; i++)
    if (read_lens(ids->cameraIds[i], &all[n]) && all[n].facing == facing && usable(&all[n])) n++;
  ACameraManager_deleteCameraIdList(ids);
  memset(out, 0, sizeof(*out));
  if (pinned) {
    for (int i = 0; i < n; i++)
      if (!strcmp(all[i].id, pinned)) { out->lens = all[i]; return true; }
    say("IKCAMERA id %s is not a usable camera of that facing", pinned);
    return false;
  }
  const Lens *main = NULL;
  for (int i = 0; i < n && !main; i++) if (!all[i].logical) main = &all[i];
  for (int i = 0; i < n && !main; i++) main = &all[i];
  if (!main) return false;
  if (mode != 6) { out->lens = *main; return true; }
  const Lens *wide = NULL;
  for (int i = 0; i < n; i++)
    if (!all[i].logical && all[i].focal > 0 && main->focal > 0 && all[i].focal < main->focal &&
        (!wide || all[i].focal < wide->focal))
      wide = &all[i];
  if (wide) { out->lens = *wide; return true; }
  for (int i = 0; i < n; i++)
    if (all[i].zoom_min > 0 && all[i].zoom_min < 0.95f) {
      out->lens = all[i];
      out->zoom = all[i].zoom_min;
      return true;
    }
  return false;
}

static void json_lens(FILE *f, const char *name, const Choice *c, bool *first) {
  const Lens *l = &c->lens;
  Size s = still_size(l);
  fprintf(f, "%s\n  \"%s\": {\"width\": %d, \"height\": %d", *first ? "" : ",", name, s.w, s.h);
  if (l->pixel_size > 0 && !c->zoom) fprintf(f, ", \"PixelSize\": %.6g", l->pixel_size);
  if (l->focal > 0) fprintf(f, ", \"FocalLength\": %.6g", c->zoom ? l->focal * c->zoom : l->focal);
  if (l->aperture > 0 && !c->zoom) fprintf(f, ", \"LensFNumber\": %.6g", l->aperture);
  if (l->min_focus >= 0 && !c->zoom) fprintf(f, ", \"hasAutoFocus\": %s", l->min_focus > 0 ? "true" : "false");
  fputc('}', f);
  *first = false;
}

static int print_caps(void) {
  static const struct { int mode; const char *name; } kinds[] = {
      {5, "Back Camera"}, {6, "Back Ultra Wide Camera"}, {7, "Front Camera"}};
  bool first = true;
  fputc('{', stdout);
  for (unsigned i = 0; i < sizeof(kinds) / sizeof(kinds[0]); i++) {
    Choice c;
    if (!choose(kinds[i].mode, &c)) continue;
    json_lens(stdout, kinds[i].name, &c, &first);
    say("%s: camera %s%s", kinds[i].name, c.lens.id, c.zoom ? " at its widest zoom" : "");
  }
  fputs(first ? "}\n" : "\n}\n", stdout);
  return 0;
}

// ---- NV12 ----

// Copies one plane of a w x h source turned by `rot` (clockwise) into dst, `step` apart (2 for
// the interleaved chroma).
static void plane(const uint8_t *src, int row, int pixel, uint8_t *dst, int w, int h, int step, int rot) {
  if (rot == 0 && step == 1 && pixel == 1) {
    for (int y = 0; y < h; y++) memcpy(dst + (size_t)y * w, src + (size_t)y * row, w);
    return;
  }
  int ow = rot == 90 || rot == 270 ? h : w;
  for (int y = 0; y < h; y++) {
    const uint8_t *s = src + (size_t)y * row;
    for (int x = 0; x < w; x++) {
      int ox, oy;
      switch (rot) {
        case 90: ox = h - 1 - y; oy = x; break;
        case 180: ox = w - 1 - x; oy = h - 1 - y; break;
        case 270: ox = y; oy = w - 1 - x; break;
        default: ox = x; oy = y;
      }
      dst[((size_t)oy * ow + ox) * step] = s[(size_t)x * pixel];
    }
  }
}

static bool to_nv12(AImage *img, uint8_t *dst, int w, int h, int rot) {
  uint8_t *p[3];
  int len, rs[3], ps[3];
  for (int i = 0; i < 3; i++)
    if (AImage_getPlaneData(img, i, &p[i], &len) || AImage_getPlaneRowStride(img, i, &rs[i]) ||
        AImage_getPlanePixelStride(img, i, &ps[i]))
      return false;
  plane(p[0], rs[0], ps[0], dst, w, h, 1, rot);
  uint8_t *uv = dst + (size_t)w * h;
  if (rot == 0 && ps[1] == 2 && ps[2] == 2 && p[2] == p[1] + 1 && rs[1] == rs[2]) {
    // Already NV12 (U first, interleaved): rows as they are.
    for (int y = 0; y < h / 2; y++) memcpy(uv + (size_t)y * w, p[1] + (size_t)y * rs[1], w);
    return true;
  }
  plane(p[1], rs[1], ps[1], uv, w / 2, h / 2, 2, rot);
  plane(p[2], rs[2], ps[2], uv + 1, w / 2, h / 2, 2, rot);
  return true;
}

// ---- The link ----

// One stream of the open camera: tag 0 the preview, 1 the stills. The image callbacks run on the
// readers' own threads, the sender on its own, the client's requests on its socket thread; all
// of them meet under g_lock, and a stream is only ever reused (never freed) so that a late
// callback finds `reader` cleared rather than freed memory.
typedef struct {
  AImageReader *reader;
  int tag, w, h, rot;  // w, h: the reader's; rot: the copy's turn
  uint8_t *frame;      // [tag][timestamp][NV12]
  size_t size;
  bool full, sending;
} Stream;

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_cond = PTHREAD_COND_INITIALIZER;
static Stream g_stream[2];
static int g_fd = -1;          // the current client
static int g_pending_shots;    // stills asked of a preview-only session

// The camera, opened and closed by client threads one at a time.
static pthread_mutex_t g_cam = PTHREAD_MUTEX_INITIALIZER;
static ACameraDevice *g_device;
static ACameraCaptureSession *g_session;
static ACaptureSessionOutputContainer *g_outputs;
static ACaptureSessionOutput *g_out[2];
static ACameraOutputTarget *g_target[2];
static int g_rotate = -1;  // ROTATE_AND_CROP for the requests, -1 none
static float g_zoom;
static int g_owner = -1;   // the client fd the camera is open for

static void hang_up(int fd) {
  if (fd >= 0) shutdown(fd, SHUT_RDWR);
}

static void take_image(Stream *s) {
  AImage *img = NULL;
  int err = s->tag ? AImageReader_acquireNextImage(s->reader, &img)
                   : AImageReader_acquireLatestImage(s->reader, &img);
  if (err || !img) return;
  // Preview frames are drained even while the last one is still on its way.
  if (!s->full) {
    int64_t ts = 0;
    AImage_getTimestamp(img, &ts);
    memcpy(s->frame + 1, &ts, 8);
    if (to_nv12(img, s->frame + 9, s->w, s->h, s->rot)) {
      s->frame[0] = s->tag;
      if (!s->tag && g_pending_shots > 0) {
        s->frame[0] = 1;  // no still stream: this preview is the still
        g_pending_shots--;
      }
      s->full = true;
      pthread_cond_broadcast(&g_cond);
    }
  }
  AImage_delete(img);
}

static void on_image(void *ctx, AImageReader *reader) {
  Stream *s = ctx;
  pthread_mutex_lock(&g_lock);
  // A still waits in its reader while the last one is sent (the sender asks again).
  if (s->reader == reader && !(s->tag && s->full)) take_image(s);
  pthread_mutex_unlock(&g_lock);
}

static bool send_all(int fd, const uint8_t *p, size_t n) {
  while (n) {
    ssize_t k = send(fd, p, n, MSG_NOSIGNAL);
    if (k < 0 && errno == EINTR) continue;
    if (k <= 0) return false;
    p += k;
    n -= (size_t)k;
  }
  return true;
}

static void *sender(void *arg) {
  (void)arg;
  pthread_mutex_lock(&g_lock);
  for (;;) {
    Stream *s = NULL;
    for (int i = 0; i < 2 && !s; i++)
      if (g_stream[i].full && !g_stream[i].sending) s = &g_stream[i];
    if (!s) {
      pthread_cond_wait(&g_cond, &g_lock);
      continue;
    }
    s->sending = true;
    int fd = g_fd;
    pthread_mutex_unlock(&g_lock);
    bool ok = fd >= 0 && send_all(fd, s->frame, s->size);
    pthread_mutex_lock(&g_lock);
    if (!ok) hang_up(fd);
    s->sending = false;
    s->full = false;
    if (s->tag && s->reader) take_image(s);  // the next still, if one waited
    pthread_cond_broadcast(&g_cond);
  }
  return NULL;
}

static void noop_session(void *c, ACameraCaptureSession *s) { (void)c; (void)s; }
static void on_device_lost(void *ctx, ACameraDevice *d) {
  (void)d;
  say("camera disconnected");
  hang_up((int)(intptr_t)ctx);
}
static void on_device_error(void *ctx, ACameraDevice *d, int err) {
  say("camera error %d", err);
  on_device_lost(ctx, d);
}
static void on_capture_failed(void *ctx, ACameraCaptureSession *s, ACaptureRequest *r, void *f) {
  (void)s; (void)r; (void)f;
  say("still capture failed");
  hang_up((int)(intptr_t)ctx);
}

static ACameraCaptureSession_stateCallbacks g_session_cb = {NULL, noop_session, noop_session, noop_session};
static ACameraDevice_StateCallbacks g_device_cb;

// Closes the camera; with `owner` >= 0 only if it is open for that client.
static void release(int owner) {
  pthread_mutex_lock(&g_cam);
  if (owner >= 0 && owner != g_owner) {
    pthread_mutex_unlock(&g_cam);
    return;
  }
  AImageReader *readers[2];
  pthread_mutex_lock(&g_lock);
  for (int i = 0; i < 2; i++) {
    readers[i] = g_stream[i].reader;
    g_stream[i].reader = NULL;
  }
  if (g_fd == g_owner) g_fd = -1;
  hang_up(g_owner);
  while (g_stream[0].sending || g_stream[1].sending) pthread_cond_wait(&g_cond, &g_lock);
  pthread_mutex_unlock(&g_lock);
  if (g_session) ACameraCaptureSession_close(g_session);
  if (g_device) ACameraDevice_close(g_device);
  for (int i = 0; i < 2; i++) {
    if (g_target[i]) ACameraOutputTarget_free(g_target[i]);
    if (g_out[i]) ACaptureSessionOutput_free(g_out[i]);
    if (readers[i]) AImageReader_delete(readers[i]);
    g_target[i] = NULL;
    g_out[i] = NULL;
  }
  if (g_outputs) ACaptureSessionOutputContainer_free(g_outputs);
  g_session = NULL;
  g_device = NULL;
  g_outputs = NULL;
  pthread_mutex_lock(&g_lock);
  for (int i = 0; i < 2; i++) {
    free(g_stream[i].frame);
    memset(&g_stream[i], 0, sizeof(g_stream[i]));
  }
  g_pending_shots = 0;
  pthread_mutex_unlock(&g_lock);
  g_owner = -1;
  pthread_mutex_unlock(&g_cam);
}

static ACaptureRequest *request(int template, int stream) {
  ACaptureRequest *r = NULL;
  if (ACameraDevice_createCaptureRequest(g_device, template, &r) || !r) return NULL;
  if (g_rotate >= 0) {
    uint8_t v = (uint8_t)g_rotate;
    ACaptureRequest_setEntry_u8(r, SCALER_ROTATE_AND_CROP, 1, &v);
  }
  if (g_zoom > 0) ACaptureRequest_setEntry_float(r, CONTROL_ZOOM_RATIO, 1, &g_zoom);
  ACaptureRequest_addTarget(r, g_target[stream]);
  return r;
}

static bool add_stream(int i, Size size, int rot) {
  Stream *s = &g_stream[i];
  AImageReader *reader = NULL;
  // Stills go one at a time, so two buffers do for them; the preview keeps three to drain.
  if (AImageReader_new(size.w, size.h, FORMAT_YUV_420_888, i ? 2 : 3, &reader) || !reader) return false;
  static AImageReader_ImageListener listeners[2];
  listeners[i] = (AImageReader_ImageListener){s, on_image};
  ANativeWindow *win = NULL;
  pthread_mutex_lock(&g_lock);
  s->tag = i;
  s->w = size.w;
  s->h = size.h;
  s->rot = rot;
  s->size = 9 + (size_t)size.w * size.h * 3 / 2;
  s->frame = malloc(s->size);
  s->reader = reader;
  pthread_mutex_unlock(&g_lock);
  if (!s->frame || AImageReader_setImageListener(reader, &listeners[i]) ||
      AImageReader_getWindow(reader, &win) || ACaptureSessionOutput_create(win, &g_out[i]) ||
      ACameraOutputTarget_create(win, &g_target[i]))
    return false;
  return true;
}

static bool drop_still(void) {
  pthread_mutex_lock(&g_lock);
  AImageReader *r = g_stream[1].reader;
  g_stream[1].reader = NULL;
  pthread_mutex_unlock(&g_lock);
  if (g_target[1]) ACameraOutputTarget_free(g_target[1]);
  if (g_out[1]) ACaptureSessionOutput_free(g_out[1]);
  if (r) AImageReader_delete(r);
  g_target[1] = NULL;
  g_out[1] = NULL;
  pthread_mutex_lock(&g_lock);
  free(g_stream[1].frame);
  memset(&g_stream[1], 0, sizeof(g_stream[1]));
  pthread_mutex_unlock(&g_lock);
  return true;
}

static bool configure(void) {
  if (g_outputs) ACaptureSessionOutputContainer_free(g_outputs);
  g_outputs = NULL;
  if (ACaptureSessionOutputContainer_create(&g_outputs)) return false;
  for (int i = 0; i < 2; i++)
    if (g_out[i]) ACaptureSessionOutputContainer_add(g_outputs, g_out[i]);
  return ACameraDevice_createCaptureSession(g_device, g_outputs, &g_session_cb, &g_session) == 0;
}

static bool open_camera(int fd, int mode) {
  Choice c;
  if (!choose(mode, &c)) {
    say("no camera for stream %d", mode);
    return false;
  }
  const Lens *l = &c.lens;
  // As the app: the guest wants the sensor turned by (mount + 270) mod 360; the ISP turns it
  // where it can (ROTATE_AND_CROP), else the copy does.
  int degrees = (l->orientation + 270) % 360, rot = degrees;
  g_rotate = -1;
  if (degrees && l->nrotate >= 0) {
    int wanted = degrees / 90;
    g_rotate = 0;
    for (int i = 0; i < l->nrotate; i++)
      if (l->rotate_modes[i] == wanted) g_rotate = wanted;
    if (g_rotate) rot = 0;
  }
  g_zoom = c.zoom;
  g_device_cb = (ACameraDevice_StateCallbacks){(void *)(intptr_t)fd, on_device_lost, on_device_error};
  int err = ACameraManager_openCamera(g_manager, l->id, &g_device_cb, &g_device);
  if (err || !g_device) {
    say("cannot open camera %s (%d)", l->id, err);
    g_device = NULL;
    return false;
  }
  g_owner = fd;
  Size still = still_size(l), preview = preview_size(l);
  if (!preview.w) preview = still;
  if (!add_stream(0, preview, rot)) return false;
  if ((still.w != preview.w || still.h != preview.h) && !add_stream(1, still, rot)) return false;
  if (!configure()) {
    // Camera2 can refuse the pair: the preview stands in for stills then.
    if (!g_stream[1].reader || !drop_still() || !configure()) {
      say("camera %s refused its streams", l->id);
      return false;
    }
  }
  Size sent = g_stream[1].reader ? still : preview;
  bool swap = rot == 90 || rot == 270;
  int32_t dims[4] = {swap ? preview.h : preview.w, swap ? preview.w : preview.h,
                     swap ? sent.h : sent.w, swap ? sent.w : sent.h};
  if (!send_all(fd, (const uint8_t *)dims, sizeof(dims))) return false;
  say("camera %s for stream %d: preview %dx%d, still %dx%d, copy turn %d, ISP turn %d%s", l->id, mode,
       preview.w, preview.h, sent.w, sent.h, rot, g_rotate, c.zoom ? ", widest zoom" : "");
  // The header is out: frames may follow.
  pthread_mutex_lock(&g_lock);
  g_fd = fd;
  pthread_mutex_unlock(&g_lock);
  ACaptureRequest *r = request(TEMPLATE_PREVIEW, 0);
  err = r ? ACameraCaptureSession_setRepeatingRequest(g_session, NULL, 1, &r, NULL) : -1;
  if (r) ACaptureRequest_free(r);
  if (err) say("preview request failed (%d)", err);
  return err == 0;
}

static void shoot(int fd) {
  pthread_mutex_lock(&g_cam);
  if (g_owner == fd && g_session) {
    pthread_mutex_lock(&g_lock);
    bool preview_only = !g_stream[1].reader;
    if (preview_only) g_pending_shots++;
    pthread_mutex_unlock(&g_lock);
    if (!preview_only) {
      static ACameraCaptureSession_captureCallbacks cb;
      cb = (ACameraCaptureSession_captureCallbacks){.context = (void *)(intptr_t)fd,
                                                    .onCaptureFailed = on_capture_failed};
      ACaptureRequest *r = request(TEMPLATE_STILL_CAPTURE, 1);
      if (!r || ACameraCaptureSession_capture(g_session, &cb, 1, &r, NULL)) hang_up(fd);
      if (r) ACaptureRequest_free(r);
    }
  }
  pthread_mutex_unlock(&g_cam);
}

static void *client(void *arg) {
  int fd = (int)(intptr_t)arg;
  struct ucred peer;
  socklen_t len = sizeof(peer);
  struct timeval timeout = {5, 0}, none = {0, 0};
  uint8_t mode = 0;
  if (getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &peer, &len) || peer.uid != getuid()) goto out;
  setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
  if (recv(fd, &mode, 1, 0) != 1 || (mode != 5 && mode != 6 && mode != 7)) goto out;
  setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &none, sizeof(none));
  // A new client takes the camera from the last one.
  release(-1);
  pthread_mutex_lock(&g_cam);
  bool ok = open_camera(fd, mode);
  pthread_mutex_unlock(&g_cam);
  if (ok) {
    uint8_t b;
    while (recv(fd, &b, 1, 0) == 1 && b == 1) shoot(fd);
  }
  release(fd);
out:
  close(fd);
  return NULL;
}

int main(int argc, char **argv) {
  if (argc != 2) {
    fprintf(stderr, "usage: ikcamerad SOCKET | --caps\n");
    return 2;
  }
  if (!load_ndk() || !(g_manager = ACameraManager_create())) return 1;
  if (!strcmp(argv[1], "--caps")) return print_caps();

  struct sockaddr_un addr = {.sun_family = AF_UNIX};
  if (strlen(argv[1]) >= sizeof(addr.sun_path)) {
    say("socket path too long");
    return 1;
  }
  strcpy(addr.sun_path, argv[1]);
  int ls = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
  unlink(argv[1]);
  mode_t old = umask(077);
  if (ls < 0 || bind(ls, (struct sockaddr *)&addr, sizeof(addr)) || listen(ls, 4)) {
    say("cannot listen on %s: %s", argv[1], strerror(errno));
    return 1;
  }
  umask(old);
  pthread_t t;
  pthread_create(&t, NULL, sender, NULL);
  say("listening on %s", argv[1]);
  for (;;) {
    int fd = accept4(ls, NULL, NULL, SOCK_CLOEXEC);
    if (fd < 0) {
      if (errno == EINTR) continue;
      say("accept: %s", strerror(errno));
      return 1;
    }
    if (pthread_create(&t, NULL, client, (void *)(intptr_t)fd)) close(fd);
    else pthread_detach(t);
  }
}
