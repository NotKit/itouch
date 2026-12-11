// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 TheKit <thekit@disroot.org>
//
// VK_LAYER_UT_ikdisplay: the swapchains of gpu-host's display, backed by buffers the program
// that shows them (ikpanel) allocates. Over a SOCK_SEQPACKET socket in the abstract namespace
// ($IKDISPLAY_SOCKET, "ikpanel.display"), 32-bit little-endian words, the layer connecting:
//
//   layer -> ikpanel  'IKSW' width height hal_format count   a swapchain wants `count` buffers
//   ikpanel -> layer  'IKBF' index stride size                one buffer, its dma-buf with it
//   layer -> ikpanel  'IKFR' index seq has_fence              the image `index` is presented; with
//                                                             has_fence, a sync file signalled when
//                                                             the GPU has drawn it
//   ikpanel -> layer  'IKRL' index seq                        frame `seq` in `index` is off the screen
//
// The images import the buffers as linear (DRM_FORMAT_MOD_LINEAR, the buffer's stride), so the
// GPU draws straight into what ikpanel samples. Without ikpanel the swapchain's images are the
// layer's own and presents go nowhere; ikdisplay_attached() (gpu-host asks it) then looks for a
// listener now and then, and once there is one the swapchain says it is out of date, and the one
// made in its place takes ikpanel's buffers. A lost connection makes it out of date the same way.
#define _GNU_SOURCE
#include <errno.h>
#include <poll.h>
#include <stdarg.h>
#include <pthread.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>
#include <vulkan/vk_layer.h>
#include <vulkan/vulkan.h>

#define EXPORT __attribute__((visibility("default")))
#define MSG_SWAPCHAIN 0x57534b49u  // 'IKSW'
#define MSG_BUFFER 0x46424b49u     // 'IKBF'
#define MSG_FRAME 0x52464b49u      // 'IKFR'
#define MSG_RELEASE 0x4c524b49u    // 'IKRL'
#define MAX_IMAGES 8
#define HAL_PIXEL_FORMAT_RGBA_8888 1

static void say(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
static void say(const char* fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  fputs("ikdisplay: ", stderr);
  vfprintf(stderr, fmt, ap);
  fputc('\n', stderr);
  va_end(ap);
}

static uint64_t now_ms(void) {
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return (uint64_t)t.tv_sec * 1000 + (uint64_t)t.tv_nsec / 1000000;
}

// ---- dispatch -------------------------------------------------------------------------------

static inline void* key(const void* dispatchable) { return *(void* const*)dispatchable; }

struct inst {
  void* key;
  VkInstance instance;
  PFN_vkGetInstanceProcAddr gipa;
  PFN_vkDestroyInstance DestroyInstance;
  PFN_vkEnumerateDeviceExtensionProperties EnumerateDeviceExtensionProperties;
  PFN_vkGetPhysicalDeviceSurfaceFormatsKHR GetPhysicalDeviceSurfaceFormatsKHR;
  PFN_vkGetPhysicalDeviceSurfaceFormats2KHR GetPhysicalDeviceSurfaceFormats2KHR;
  PFN_vkGetPhysicalDeviceMemoryProperties GetPhysicalDeviceMemoryProperties;
  struct inst* next;
};

struct dev {
  void* key;
  VkDevice device;
  VkPhysicalDevice physical;
  struct inst* in;
  PFN_vkGetDeviceProcAddr gdpa;
  PFN_vkDestroyDevice DestroyDevice;
  PFN_vkCreateImage CreateImage;
  PFN_vkDestroyImage DestroyImage;
  PFN_vkGetImageMemoryRequirements GetImageMemoryRequirements;
  PFN_vkAllocateMemory AllocateMemory;
  PFN_vkFreeMemory FreeMemory;
  PFN_vkBindImageMemory BindImageMemory;
  PFN_vkGetMemoryFdPropertiesKHR GetMemoryFdPropertiesKHR;
  PFN_vkQueueSubmit QueueSubmit;
  PFN_vkCreateSemaphore CreateSemaphore;
  PFN_vkDestroySemaphore DestroySemaphore;
  PFN_vkGetSemaphoreFdKHR GetSemaphoreFdKHR;
  PFN_vkImportSemaphoreFdKHR ImportSemaphoreFdKHR;
  PFN_vkImportFenceFdKHR ImportFenceFdKHR;
  struct dev* next;
};

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static struct inst* g_insts;
static struct dev* g_devs;

static struct inst* inst_of(const void* d) {
  void* k = key(d);
  pthread_mutex_lock(&g_lock);
  struct inst* i = g_insts;
  while (i && i->key != k) i = i->next;
  pthread_mutex_unlock(&g_lock);
  return i;
}

static struct dev* dev_of(const void* d) {
  void* k = key(d);
  pthread_mutex_lock(&g_lock);
  struct dev* i = g_devs;
  while (i && i->key != k) i = i->next;
  pthread_mutex_unlock(&g_lock);
  return i;
}

// ---- the connection to ikpanel ------------------------------------------------------------

static int connect_consumer(void) {
  const char* name = getenv("IKDISPLAY_SOCKET");
  if (!name || !*name) name = "ikpanel.display";
  int fd = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0);
  if (fd < 0) return -1;
  struct sockaddr_un a = {.sun_family = AF_UNIX};
  size_t n = strlen(name);
  if (n > sizeof a.sun_path - 1) n = sizeof a.sun_path - 1;
  memcpy(a.sun_path + 1, name, n);  // abstract
  if (connect(fd, (struct sockaddr*)&a, (socklen_t)(offsetof(struct sockaddr_un, sun_path) + 1 + n)) != 0) {
    close(fd);
    return -1;
  }
  return fd;
}

static bool send_words(int fd, const uint32_t* w, size_t count, int pass_fd) {
  struct iovec iov = {(void*)w, count * 4};
  char control[CMSG_SPACE(sizeof(int))];
  struct msghdr m = {.msg_iov = &iov, .msg_iovlen = 1};
  if (pass_fd >= 0) {
    memset(control, 0, sizeof control);
    m.msg_control = control;
    m.msg_controllen = sizeof control;
    struct cmsghdr* c = CMSG_FIRSTHDR(&m);
    c->cmsg_level = SOL_SOCKET;
    c->cmsg_type = SCM_RIGHTS;
    c->cmsg_len = CMSG_LEN(sizeof(int));
    memcpy(CMSG_DATA(c), &pass_fd, sizeof(int));
  }
  ssize_t r;
  do r = sendmsg(fd, &m, MSG_NOSIGNAL);
  while (r < 0 && errno == EINTR);
  return r == (ssize_t)(count * 4);
}

// One message: its words (up to 8) and the descriptor it carried (-1: none). 0 on EOF or error,
// -1 when nothing came within `timeout_ms`.
static int recv_words(int fd, uint32_t* w, int* got_fd, int timeout_ms) {
  *got_fd = -1;
  struct pollfd p = {fd, POLLIN, 0};
  int r = poll(&p, 1, timeout_ms);
  if (r == 0) return -1;
  if (r < 0) return errno == EINTR ? -1 : 0;
  char control[CMSG_SPACE(sizeof(int) * 4)];
  struct iovec iov = {w, 8 * 4};
  struct msghdr m = {.msg_iov = &iov, .msg_iovlen = 1, .msg_control = control, .msg_controllen = sizeof control};
  ssize_t n = recvmsg(fd, &m, MSG_CMSG_CLOEXEC);
  if (n <= 0) return 0;
  for (struct cmsghdr* c = CMSG_FIRSTHDR(&m); c; c = CMSG_NXTHDR(&m, c))
    if (c->cmsg_level == SOL_SOCKET && c->cmsg_type == SCM_RIGHTS) {
      int fds[4];
      size_t k = (c->cmsg_len - CMSG_LEN(0)) / sizeof(int);
      memcpy(fds, CMSG_DATA(c), k * sizeof(int));
      for (size_t i = 0; i < k; i++) {
        if (*got_fd < 0) *got_fd = fds[i];
        else close(fds[i]);
      }
    }
  return (int)(n / 4);
}

// ---- swapchains ---------------------------------------------------------------------------

enum image_state { FREE, ACQUIRED, AT_CONSUMER };

struct swapchain {
  struct dev* d;
  VkExtent2D extent;
  VkFormat format;
  uint32_t count;
  VkImage images[MAX_IMAGES];
  VkDeviceMemory memory[MAX_IMAGES];
  VkSemaphore drawn[MAX_IMAGES];  // signalled by a present's submit, exported as a sync file
  enum image_state state[MAX_IMAGES];
  uint32_t seq[MAX_IMAGES];       // the frame each image last went to ikpanel as
  uint64_t sent_at[MAX_IMAGES];
  uint32_t next_seq;
  uint32_t round;                 // round robin where there is no consumer
  int sock;                       // -1: no consumer, the layer's own images
  bool out_of_date;
  pthread_mutex_t lock;
  // IKDISPLAY_STATS: frames, acquire waits and steals, logged every 5 s
  uint64_t stats_at, wait_ms, wait_max;
  uint32_t frames, steals, waited;
};

// Whether some swapchain shows through ikpanel, or one could: gpu-host's display's "showing".
static pthread_mutex_t g_sc_lock = PTHREAD_MUTEX_INITIALIZER;
static struct swapchain* g_swapchains[4];
static uint64_t g_last_probe;
// After ikpanel failed to answer (Lomiri stopped it), it is not asked again for a while:
// each try holds up a swapchain's creation.
static uint64_t g_quiet_until;

EXPORT int ikdisplay_attached(void) {
  pthread_mutex_lock(&g_sc_lock);
  int attached = 0;
  bool any = false;
  for (int i = 0; i < 4; i++) {
    struct swapchain* s = g_swapchains[i];
    if (!s) continue;
    any = true;
    if (s->sock >= 0 && !s->out_of_date) attached = 1;
  }
  // Detached: is anyone listening now? Then the next acquire makes a swapchain over its buffers.
  if (!attached && any && now_ms() - g_last_probe >= 500 && now_ms() >= g_quiet_until) {
    g_last_probe = now_ms();
    int fd = connect_consumer();
    if (fd >= 0) {
      close(fd);
      for (int i = 0; i < 4; i++)
        if (g_swapchains[i]) g_swapchains[i]->out_of_date = true;
      attached = 1;
    }
  }
  // No swapchain at all yet (the window is still opening): say yes where ikpanel listens.
  if (!any && now_ms() - g_last_probe >= 500 && now_ms() >= g_quiet_until) {
    g_last_probe = now_ms();
    int fd = connect_consumer();
    if (fd >= 0) close(fd), attached = 1;
  }
  pthread_mutex_unlock(&g_sc_lock);
  return attached;
}

static uint32_t find_memory_type(struct dev* d, uint32_t bits, VkMemoryPropertyFlags want) {
  VkPhysicalDeviceMemoryProperties p;
  d->in->GetPhysicalDeviceMemoryProperties(d->physical, &p);
  for (uint32_t i = 0; i < p.memoryTypeCount; i++)
    if ((bits & (1u << i)) && (p.memoryTypes[i].propertyFlags & want) == want) return i;
  for (uint32_t i = 0; i < p.memoryTypeCount; i++)
    if (bits & (1u << i)) return i;
  return UINT32_MAX;
}

static void destroy_images(struct swapchain* s) {
  struct dev* d = s->d;
  for (uint32_t i = 0; i < s->count; i++) {
    if (s->images[i]) d->DestroyImage(d->device, s->images[i], NULL);
    if (s->memory[i]) d->FreeMemory(d->device, s->memory[i], NULL);
    if (s->drawn[i]) d->DestroySemaphore(d->device, s->drawn[i], NULL);
    s->images[i] = VK_NULL_HANDLE, s->memory[i] = VK_NULL_HANDLE, s->drawn[i] = VK_NULL_HANDLE;
  }
}

// The image `i` over ikpanel's dma-buf `fd` (stride bytes a row), or over memory of its own
// (fd -1).
static VkResult make_image(struct swapchain* s, uint32_t i, const VkSwapchainCreateInfoKHR* ci, int fd,
                           uint32_t stride) {
  struct dev* d = s->d;
  VkImageCreateInfo info = {
      .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
      .flags = (ci->flags & VK_SWAPCHAIN_CREATE_MUTABLE_FORMAT_BIT_KHR) ? VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT : 0,
      .imageType = VK_IMAGE_TYPE_2D,
      .format = ci->imageFormat,
      .extent = {ci->imageExtent.width, ci->imageExtent.height, 1},
      .mipLevels = 1,
      .arrayLayers = 1,
      .samples = VK_SAMPLE_COUNT_1_BIT,
      .tiling = VK_IMAGE_TILING_OPTIMAL,
      .usage = ci->imageUsage,
      .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
      .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
  };
  VkSubresourceLayout plane = {.offset = 0, .rowPitch = stride};
  VkImageDrmFormatModifierExplicitCreateInfoEXT modifier = {
      .sType = VK_STRUCTURE_TYPE_IMAGE_DRM_FORMAT_MODIFIER_EXPLICIT_CREATE_INFO_EXT,
      .drmFormatModifier = 0,  // DRM_FORMAT_MOD_LINEAR
      .drmFormatModifierPlaneCount = 1,
      .pPlaneLayouts = &plane,
  };
  VkExternalMemoryImageCreateInfo external = {
      .sType = VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO,
      .pNext = &modifier,
      .handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT,
  };
  const void* chain = ci->pNext;  // a format list, for a mutable format, goes on
  const VkImageFormatListCreateInfo* list = NULL;
  for (const VkBaseInStructure* b = chain; b; b = b->pNext)
    if (b->sType == VK_STRUCTURE_TYPE_IMAGE_FORMAT_LIST_CREATE_INFO) list = (const void*)b;
  VkImageFormatListCreateInfo list_copy;
  if (list) {
    list_copy = *list;
    list_copy.pNext = fd >= 0 ? &external : NULL;
    info.pNext = &list_copy;
  } else if (fd >= 0) {
    info.pNext = &external;
  }
  if (fd >= 0) info.tiling = VK_IMAGE_TILING_DRM_FORMAT_MODIFIER_EXT;
  VkResult r = d->CreateImage(d->device, &info, NULL, &s->images[i]);
  if (r != VK_SUCCESS) {
    say("vkCreateImage (%s): %d", fd >= 0 ? "ikpanel's buffer" : "own", r);
    return r;
  }
  VkMemoryRequirements req;
  d->GetImageMemoryRequirements(d->device, s->images[i], &req);
  VkMemoryDedicatedAllocateInfo dedicated = {
      .sType = VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO, .image = s->images[i]};
  VkImportMemoryFdInfoKHR import = {
      .sType = VK_STRUCTURE_TYPE_IMPORT_MEMORY_FD_INFO_KHR,
      .pNext = &dedicated,
      .handleType = VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT,
  };
  uint32_t bits = req.memoryTypeBits;
  if (fd >= 0) {
    VkMemoryFdPropertiesKHR props = {.sType = VK_STRUCTURE_TYPE_MEMORY_FD_PROPERTIES_KHR};
    if (d->GetMemoryFdPropertiesKHR(d->device, VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT, fd, &props) ==
        VK_SUCCESS)
      bits &= props.memoryTypeBits;
    import.fd = dup(fd);  // the driver owns it on success
  }
  VkMemoryAllocateInfo alloc = {
      .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
      .pNext = fd >= 0 ? (const void*)&import : (const void*)&dedicated,
      .allocationSize = req.size,
      .memoryTypeIndex = find_memory_type(d, bits, fd >= 0 ? 0 : VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT),
  };
  r = d->AllocateMemory(d->device, &alloc, NULL, &s->memory[i]);
  if (r != VK_SUCCESS) {
    if (fd >= 0) close(import.fd);
    say("vkAllocateMemory (%s, %llu bytes): %d", fd >= 0 ? "import" : "own", (unsigned long long)req.size, r);
    return r;
  }
  r = d->BindImageMemory(d->device, s->images[i], s->memory[i], 0);
  if (r != VK_SUCCESS) return r;
  VkExportSemaphoreCreateInfo exp = {.sType = VK_STRUCTURE_TYPE_EXPORT_SEMAPHORE_CREATE_INFO,
                                     .handleTypes = VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_SYNC_FD_BIT};
  VkSemaphoreCreateInfo sem = {.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO, .pNext = &exp};
  return d->CreateSemaphore(d->device, &sem, NULL, &s->drawn[i]);
}

// ikpanel's buffers for the swapchain: the request, then a buffer message for each image.
static bool attach(struct swapchain* s, const VkSwapchainCreateInfoKHR* ci) {
  int sock = connect_consumer();
  if (sock < 0) return false;
  uint32_t req[5] = {MSG_SWAPCHAIN, ci->imageExtent.width, ci->imageExtent.height, HAL_PIXEL_FORMAT_RGBA_8888,
                     s->count};
  if (!send_words(sock, req, 5, -1)) goto fail;
  for (uint32_t got = 0; got < s->count; got++) {
    uint32_t w[8];
    int fd;
    int n = recv_words(sock, w, &fd, 500);
    if (n < 4 || w[0] != MSG_BUFFER || w[1] >= s->count || fd < 0) {
      if (fd >= 0) close(fd);
      say("ikpanel gave no buffer %u (%d words)", got, n);
      g_quiet_until = now_ms() + 10000;
      goto fail;
    }
    VkResult r = make_image(s, w[1], ci, fd, w[2]);
    close(fd);
    if (r != VK_SUCCESS) goto fail;
  }
  s->sock = sock;
  say("swapchain of %u images %ux%u over ikpanel's buffers", s->count, ci->imageExtent.width,
      ci->imageExtent.height);
  return true;
fail:
  close(sock);
  destroy_images(s);
  return false;
}

static VKAPI_ATTR VkResult VKAPI_CALL CreateSwapchainKHR(VkDevice device, const VkSwapchainCreateInfoKHR* ci,
                                                         const VkAllocationCallbacks* a, VkSwapchainKHR* out) {
  (void)a;
  struct dev* d = dev_of(device);
  struct swapchain* s = calloc(1, sizeof *s);
  if (!s) return VK_ERROR_OUT_OF_HOST_MEMORY;
  s->d = d;
  s->extent = ci->imageExtent;
  s->format = ci->imageFormat;
  s->count = ci->minImageCount < 3 ? 3 : ci->minImageCount;
  if (s->count > MAX_IMAGES) s->count = MAX_IMAGES;
  s->sock = -1;
  pthread_mutex_init(&s->lock, NULL);
  if (ci->oldSwapchain) {
    struct swapchain* old = (struct swapchain*)(uintptr_t)ci->oldSwapchain;
    old->out_of_date = true;
  }
  if (!attach(s, ci)) {
    for (uint32_t i = 0; i < s->count; i++) {
      VkResult r = make_image(s, i, ci, -1, 0);
      if (r != VK_SUCCESS) {
        destroy_images(s);
        free(s);
        return r;
      }
    }
    say("swapchain of %u images %ux%u, no ikpanel: presents go nowhere", s->count, ci->imageExtent.width,
        ci->imageExtent.height);
  }
  pthread_mutex_lock(&g_sc_lock);
  for (int i = 0; i < 4; i++)
    if (!g_swapchains[i]) {
      g_swapchains[i] = s;
      break;
    }
  pthread_mutex_unlock(&g_sc_lock);
  *out = (VkSwapchainKHR)(uintptr_t)s;
  return VK_SUCCESS;
}

static VKAPI_ATTR void VKAPI_CALL DestroySwapchainKHR(VkDevice device, VkSwapchainKHR sc,
                                                      const VkAllocationCallbacks* a) {
  (void)device, (void)a;
  struct swapchain* s = (struct swapchain*)(uintptr_t)sc;
  if (!s) return;
  pthread_mutex_lock(&g_sc_lock);
  for (int i = 0; i < 4; i++)
    if (g_swapchains[i] == s) g_swapchains[i] = NULL;
  pthread_mutex_unlock(&g_sc_lock);
  if (s->sock >= 0) close(s->sock);
  destroy_images(s);
  pthread_mutex_destroy(&s->lock);
  free(s);
}

static VKAPI_ATTR VkResult VKAPI_CALL GetSwapchainImagesKHR(VkDevice device, VkSwapchainKHR sc, uint32_t* count,
                                                            VkImage* images) {
  (void)device;
  struct swapchain* s = (struct swapchain*)(uintptr_t)sc;
  if (!images) {
    *count = s->count;
    return VK_SUCCESS;
  }
  uint32_t n = *count < s->count ? *count : s->count;
  memcpy(images, s->images, n * sizeof(VkImage));
  *count = n;
  return n < s->count ? VK_INCOMPLETE : VK_SUCCESS;
}

// ikpanel's releases waiting on the socket (lock held). False: the connection is gone.
static bool take_releases(struct swapchain* s, int timeout_ms) {
  for (;;) {
    uint32_t w[8];
    int fd;
    int n = recv_words(s->sock, w, &fd, timeout_ms);
    if (fd >= 0) close(fd);
    if (n < 0) return true;
    if (n == 0) {
      say("ikpanel went away: the swapchain is out of date");
      close(s->sock);
      s->sock = -1;
      s->out_of_date = true;
      return false;
    }
    if (n >= 3 && w[0] == MSG_RELEASE && w[1] < s->count && s->state[w[1]] == AT_CONSUMER && s->seq[w[1]] == w[2])
      s->state[w[1]] = FREE;
    timeout_ms = 0;
  }
}

static void signal_now(struct dev* d, VkSemaphore sem, VkFence fence) {
  if (sem) {
    VkImportSemaphoreFdInfoKHR i = {.sType = VK_STRUCTURE_TYPE_IMPORT_SEMAPHORE_FD_INFO_KHR,
                                    .semaphore = sem,
                                    .flags = VK_SEMAPHORE_IMPORT_TEMPORARY_BIT,
                                    .handleType = VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_SYNC_FD_BIT,
                                    .fd = -1};
    VkResult r = d->ImportSemaphoreFdKHR(d->device, &i);
    if (r != VK_SUCCESS) say("signalling an acquire's semaphore: %d", r);
  }
  if (fence) {
    VkImportFenceFdInfoKHR i = {.sType = VK_STRUCTURE_TYPE_IMPORT_FENCE_FD_INFO_KHR,
                                .fence = fence,
                                .flags = VK_FENCE_IMPORT_TEMPORARY_BIT,
                                .handleType = VK_EXTERNAL_FENCE_HANDLE_TYPE_SYNC_FD_BIT,
                                .fd = -1};
    VkResult r = d->ImportFenceFdKHR(d->device, &i);
    if (r != VK_SUCCESS) say("signalling an acquire's fence: %d", r);
  }
}

static VkResult acquire(struct swapchain* s, uint64_t timeout_ns, VkSemaphore sem, VkFence fence, uint32_t* index) {
  pthread_mutex_lock(&s->lock);
  if (s->out_of_date) {
    pthread_mutex_unlock(&s->lock);
    return VK_ERROR_OUT_OF_DATE_KHR;
  }
  uint32_t found = UINT32_MAX;
  if (s->sock < 0) {
    found = s->round++ % s->count;
  } else {
    // Wait for ikpanel to give one back; one it holds for long (it is stopped, or gone from the
    // screen) is taken back all the same: nobody looks at it.
    const uint64_t started = now_ms();
    uint64_t until = now_ms() + (timeout_ns == UINT64_MAX ? 1000000000ull : timeout_ns / 1000000);
    for (;;) {
      if (!take_releases(s, 0)) break;
      for (uint32_t i = 0; i < s->count && found == UINT32_MAX; i++)
        if (s->state[i] == FREE) found = i;
      if (found != UINT32_MAX) break;
      uint64_t oldest_at = UINT64_MAX;
      uint32_t oldest = 0;
      for (uint32_t i = 0; i < s->count; i++)
        if (s->state[i] == AT_CONSUMER && s->sent_at[i] < oldest_at) oldest_at = s->sent_at[i], oldest = i;
      if (oldest_at != UINT64_MAX && now_ms() - oldest_at > 100) {
        found = oldest;
        s->steals++;
        break;
      }
      if (now_ms() >= until) break;
      if (!take_releases(s, 5)) break;
    }
    if (s->out_of_date) {
      pthread_mutex_unlock(&s->lock);
      return VK_ERROR_OUT_OF_DATE_KHR;
    }
    if (found == UINT32_MAX) {
      pthread_mutex_unlock(&s->lock);
      return timeout_ns ? VK_TIMEOUT : VK_NOT_READY;
    }
    const uint64_t waited = now_ms() - started;
    s->wait_ms += waited;
    if (waited > s->wait_max) s->wait_max = waited;
    if (waited > 2) s->waited++;
  }
  s->state[found] = ACQUIRED;
  pthread_mutex_unlock(&s->lock);
  signal_now(s->d, sem, fence);
  *index = found;
  return VK_SUCCESS;
}

static VKAPI_ATTR VkResult VKAPI_CALL AcquireNextImageKHR(VkDevice device, VkSwapchainKHR sc, uint64_t timeout,
                                                          VkSemaphore sem, VkFence fence, uint32_t* index) {
  (void)device;
  return acquire((struct swapchain*)(uintptr_t)sc, timeout, sem, fence, index);
}

static VKAPI_ATTR VkResult VKAPI_CALL AcquireNextImage2KHR(VkDevice device, const VkAcquireNextImageInfoKHR* info,
                                                           uint32_t* index) {
  (void)device;
  return acquire((struct swapchain*)(uintptr_t)info->swapchain, info->timeout, info->semaphore, info->fence, index);
}

static VKAPI_ATTR VkResult VKAPI_CALL QueuePresentKHR(VkQueue queue, const VkPresentInfoKHR* info) {
  struct dev* d = dev_of(queue);
  VkResult worst = VK_SUCCESS;
  for (uint32_t k = 0; k < info->swapchainCount; k++) {
    struct swapchain* s = (struct swapchain*)(uintptr_t)info->pSwapchains[k];
    uint32_t i = info->pImageIndices[k];
    VkResult r = VK_SUCCESS;
    pthread_mutex_lock(&s->lock);
    // The present's waits are this submit's, the first swapchain's; it signals the image's
    // semaphore, whose sync file goes to ikpanel.
    VkPipelineStageFlags stages[16];
    uint32_t waits = k == 0 ? info->waitSemaphoreCount : 0;
    if (waits > 16) waits = 16;
    for (uint32_t w = 0; w < waits; w++) stages[w] = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
    const bool to_consumer = s->sock >= 0 && !s->out_of_date;
    VkSubmitInfo submit = {
        .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
        .waitSemaphoreCount = waits,
        .pWaitSemaphores = info->pWaitSemaphores,
        .pWaitDstStageMask = stages,
        .signalSemaphoreCount = to_consumer ? 1 : 0,
        .pSignalSemaphores = &s->drawn[i],
    };
    if (waits || to_consumer) r = d->QueueSubmit(queue, 1, &submit, VK_NULL_HANDLE);
    if (r == VK_SUCCESS && to_consumer) {
      int fence_fd = -1;
      VkSemaphoreGetFdInfoKHR get = {.sType = VK_STRUCTURE_TYPE_SEMAPHORE_GET_FD_INFO_KHR,
                                     .semaphore = s->drawn[i],
                                     .handleType = VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_SYNC_FD_BIT};
      if (d->GetSemaphoreFdKHR(d->device, &get, &fence_fd) != VK_SUCCESS) fence_fd = -1;
      uint32_t seq = ++s->next_seq;
      uint32_t msg[4] = {MSG_FRAME, i, seq, fence_fd >= 0};
      if (send_words(s->sock, msg, 4, fence_fd)) {
        s->state[i] = AT_CONSUMER;
        s->seq[i] = seq;
        s->sent_at[i] = now_ms();
      } else {
        s->state[i] = FREE;
        take_releases(s, 0);  // notices the connection gone
      }
      if (fence_fd >= 0) close(fence_fd);
    } else {
      s->state[i] = FREE;
    }
    if (r == VK_SUCCESS && s->out_of_date) r = VK_ERROR_OUT_OF_DATE_KHR;
    s->frames++;
    const uint64_t t = now_ms();
    if (!s->stats_at) s->stats_at = t;
    if (t - s->stats_at >= 5000) {
      if (getenv("IKDISPLAY_STATS"))
        say("stats: %.1f fps, acquire waits %u (%llu ms total, max %llu), steals %u", s->frames * 1000.0 / (t - s->stats_at),
            s->waited, (unsigned long long)s->wait_ms, (unsigned long long)s->wait_max, s->steals);
      s->stats_at = t, s->frames = s->steals = s->waited = 0, s->wait_ms = s->wait_max = 0;
    }
    pthread_mutex_unlock(&s->lock);
    if (info->pResults) info->pResults[k] = r;
    if (r != VK_SUCCESS && worst == VK_SUCCESS) worst = r;
  }
  return worst;
}

// ---- surface formats: what ikpanel's buffers are (RGBA 8888) -------------------------------

static const VkSurfaceFormatKHR kFormats[] = {
    {VK_FORMAT_R8G8B8A8_UNORM, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR},
    {VK_FORMAT_R8G8B8A8_SRGB, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR},
};
#define N_FORMATS (sizeof kFormats / sizeof kFormats[0])

static VKAPI_ATTR VkResult VKAPI_CALL GetPhysicalDeviceSurfaceFormatsKHR(VkPhysicalDevice pd, VkSurfaceKHR surface,
                                                                         uint32_t* count, VkSurfaceFormatKHR* out) {
  (void)pd, (void)surface;
  if (!out) {
    *count = N_FORMATS;
    return VK_SUCCESS;
  }
  uint32_t n = *count < N_FORMATS ? *count : N_FORMATS;
  memcpy(out, kFormats, n * sizeof *out);
  *count = n;
  return n < N_FORMATS ? VK_INCOMPLETE : VK_SUCCESS;
}

static VKAPI_ATTR VkResult VKAPI_CALL GetPhysicalDeviceSurfaceFormats2KHR(VkPhysicalDevice pd,
                                                                          const VkPhysicalDeviceSurfaceInfo2KHR* si,
                                                                          uint32_t* count,
                                                                          VkSurfaceFormat2KHR* out) {
  (void)pd, (void)si;
  if (!out) {
    *count = N_FORMATS;
    return VK_SUCCESS;
  }
  uint32_t n = *count < N_FORMATS ? *count : N_FORMATS;
  for (uint32_t i = 0; i < n; i++) out[i].surfaceFormat = kFormats[i];
  *count = n;
  return n < N_FORMATS ? VK_INCOMPLETE : VK_SUCCESS;
}

// The device's extensions less swapchain_maintenance1: the layer's swapchains have no present
// fences, and the library then waits as unextended Vulkan lets it.
static VKAPI_ATTR VkResult VKAPI_CALL EnumerateDeviceExtensionProperties(VkPhysicalDevice pd, const char* layer,
                                                                         uint32_t* count,
                                                                         VkExtensionProperties* out) {
  struct inst* in = inst_of(pd);
  if (layer) {
    if (!strcmp(layer, "VK_LAYER_UT_ikdisplay")) {
      *count = 0;
      return VK_SUCCESS;
    }
    return in->EnumerateDeviceExtensionProperties(pd, layer, count, out);
  }
  uint32_t n = 0;
  VkResult r = in->EnumerateDeviceExtensionProperties(pd, NULL, &n, NULL);
  if (r != VK_SUCCESS) return r;
  VkExtensionProperties* all = calloc(n ? n : 1, sizeof *all);
  r = in->EnumerateDeviceExtensionProperties(pd, NULL, &n, all);
  uint32_t kept = 0;
  for (uint32_t i = 0; i < n; i++)
    if (!strstr(all[i].extensionName, "swapchain_maintenance1")) all[kept++] = all[i];
  if (!out) {
    *count = kept;
  } else {
    uint32_t m = *count < kept ? *count : kept;
    memcpy(out, all, m * sizeof *out);
    *count = m;
    if (m < kept) r = VK_INCOMPLETE;
  }
  free(all);
  return r;
}

// ---- instance and device ------------------------------------------------------------------

static VKAPI_ATTR VkResult VKAPI_CALL CreateInstance(const VkInstanceCreateInfo* ci, const VkAllocationCallbacks* a,
                                                     VkInstance* out) {
  VkLayerInstanceCreateInfo* chain = (VkLayerInstanceCreateInfo*)ci->pNext;
  while (chain && !(chain->sType == VK_STRUCTURE_TYPE_LOADER_INSTANCE_CREATE_INFO && chain->function == VK_LAYER_LINK_INFO))
    chain = (VkLayerInstanceCreateInfo*)chain->pNext;
  if (!chain) return VK_ERROR_INITIALIZATION_FAILED;
  PFN_vkGetInstanceProcAddr gipa = chain->u.pLayerInfo->pfnNextGetInstanceProcAddr;
  chain->u.pLayerInfo = chain->u.pLayerInfo->pNext;
  PFN_vkCreateInstance create = (PFN_vkCreateInstance)gipa(VK_NULL_HANDLE, "vkCreateInstance");
  VkResult r = create(ci, a, out);
  if (r != VK_SUCCESS) return r;
  struct inst* in = calloc(1, sizeof *in);
  in->key = key(*out);
  in->instance = *out;
  in->gipa = gipa;
#define I(name) in->name = (PFN_vk##name)gipa(*out, "vk" #name)
  I(DestroyInstance);
  I(EnumerateDeviceExtensionProperties);
  I(GetPhysicalDeviceSurfaceFormatsKHR);
  I(GetPhysicalDeviceSurfaceFormats2KHR);
  I(GetPhysicalDeviceMemoryProperties);
#undef I
  pthread_mutex_lock(&g_lock);
  in->next = g_insts;
  g_insts = in;
  pthread_mutex_unlock(&g_lock);
  return VK_SUCCESS;
}

static VKAPI_ATTR void VKAPI_CALL DestroyInstance(VkInstance instance, const VkAllocationCallbacks* a) {
  struct inst* in = inst_of(instance);
  if (!in) return;
  pthread_mutex_lock(&g_lock);
  for (struct inst** p = &g_insts; *p; p = &(*p)->next)
    if (*p == in) {
      *p = in->next;
      break;
    }
  pthread_mutex_unlock(&g_lock);
  in->DestroyInstance(instance, a);
  free(in);
}

static const char* kNeeded[] = {
    VK_KHR_EXTERNAL_MEMORY_FD_EXTENSION_NAME,     VK_EXT_EXTERNAL_MEMORY_DMA_BUF_EXTENSION_NAME,
    VK_EXT_IMAGE_DRM_FORMAT_MODIFIER_EXTENSION_NAME, VK_KHR_EXTERNAL_SEMAPHORE_FD_EXTENSION_NAME,
    VK_KHR_EXTERNAL_FENCE_FD_EXTENSION_NAME,
};

static VKAPI_ATTR VkResult VKAPI_CALL CreateDevice(VkPhysicalDevice pd, const VkDeviceCreateInfo* ci,
                                                   const VkAllocationCallbacks* a, VkDevice* out) {
  struct inst* in = inst_of(pd);
  VkLayerDeviceCreateInfo* chain = (VkLayerDeviceCreateInfo*)ci->pNext;
  while (chain && !(chain->sType == VK_STRUCTURE_TYPE_LOADER_DEVICE_CREATE_INFO && chain->function == VK_LAYER_LINK_INFO))
    chain = (VkLayerDeviceCreateInfo*)chain->pNext;
  if (!chain) return VK_ERROR_INITIALIZATION_FAILED;
  PFN_vkGetInstanceProcAddr gipa = chain->u.pLayerInfo->pfnNextGetInstanceProcAddr;
  PFN_vkGetDeviceProcAddr gdpa = chain->u.pLayerInfo->pfnNextGetDeviceProcAddr;
  chain->u.pLayerInfo = chain->u.pLayerInfo->pNext;
  PFN_vkCreateDevice create = (PFN_vkCreateDevice)gipa(in->instance, "vkCreateDevice");

  // The extensions the layer's swapchains use, added where the device has them.
  uint32_t n = 0;
  in->EnumerateDeviceExtensionProperties(pd, NULL, &n, NULL);
  VkExtensionProperties* have = calloc(n ? n : 1, sizeof *have);
  in->EnumerateDeviceExtensionProperties(pd, NULL, &n, have);
  const char** names = calloc(ci->enabledExtensionCount + 8, sizeof *names);
  uint32_t count = 0;
  for (uint32_t i = 0; i < ci->enabledExtensionCount; i++) names[count++] = ci->ppEnabledExtensionNames[i];
  bool swapchain = false;
  for (uint32_t i = 0; i < count; i++) swapchain |= !strcmp(names[i], VK_KHR_SWAPCHAIN_EXTENSION_NAME);
  if (swapchain)
    for (size_t k = 0; k < sizeof kNeeded / sizeof kNeeded[0]; k++) {
      bool on = false, there = false;
      for (uint32_t i = 0; i < count; i++) on |= !strcmp(names[i], kNeeded[k]);
      for (uint32_t i = 0; i < n; i++) there |= !strcmp(have[i].extensionName, kNeeded[k]);
      if (!on && there) names[count++] = kNeeded[k];
      if (!there) say("the device has no %s", kNeeded[k]);
    }
  VkDeviceCreateInfo copy = *ci;
  copy.enabledExtensionCount = count;
  copy.ppEnabledExtensionNames = names;
  VkResult r = create(pd, &copy, a, out);
  free(names);
  free(have);
  if (r != VK_SUCCESS) return r;
  struct dev* d = calloc(1, sizeof *d);
  d->key = key(*out);
  d->device = *out;
  d->physical = pd;
  d->in = in;
  d->gdpa = gdpa;
#define D(name) d->name = (PFN_vk##name)gdpa(*out, "vk" #name)
  D(DestroyDevice);
  D(CreateImage);
  D(DestroyImage);
  D(GetImageMemoryRequirements);
  D(AllocateMemory);
  D(FreeMemory);
  D(BindImageMemory);
  D(GetMemoryFdPropertiesKHR);
  D(QueueSubmit);
  D(CreateSemaphore);
  D(DestroySemaphore);
  D(GetSemaphoreFdKHR);
  D(ImportSemaphoreFdKHR);
  D(ImportFenceFdKHR);
#undef D
  pthread_mutex_lock(&g_lock);
  d->next = g_devs;
  g_devs = d;
  pthread_mutex_unlock(&g_lock);
  return VK_SUCCESS;
}

static VKAPI_ATTR void VKAPI_CALL DestroyDevice(VkDevice device, const VkAllocationCallbacks* a) {
  struct dev* d = dev_of(device);
  if (!d) return;
  pthread_mutex_lock(&g_lock);
  for (struct dev** p = &g_devs; *p; p = &(*p)->next)
    if (*p == d) {
      *p = d->next;
      break;
    }
  pthread_mutex_unlock(&g_lock);
  d->DestroyDevice(device, a);
  free(d);
}

// ---- lookups --------------------------------------------------------------------------------

#define HOOK(name) \
  if (!strcmp(pName, "vk" #name)) return (PFN_vkVoidFunction)name

EXPORT VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL ikdisplay_GetDeviceProcAddr(VkDevice device, const char* pName);

EXPORT VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL ikdisplay_GetDeviceProcAddr(VkDevice device, const char* pName) {
  if (!strcmp(pName, "vkGetDeviceProcAddr")) return (PFN_vkVoidFunction)ikdisplay_GetDeviceProcAddr;
  HOOK(DestroyDevice);
  HOOK(CreateSwapchainKHR);
  HOOK(DestroySwapchainKHR);
  HOOK(GetSwapchainImagesKHR);
  HOOK(AcquireNextImageKHR);
  HOOK(AcquireNextImage2KHR);
  HOOK(QueuePresentKHR);
  struct dev* d = dev_of(device);
  return d ? d->gdpa(device, pName) : NULL;
}

EXPORT VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL ikdisplay_GetInstanceProcAddr(VkInstance instance, const char* pName) {
  if (!strcmp(pName, "vkGetInstanceProcAddr")) return (PFN_vkVoidFunction)ikdisplay_GetInstanceProcAddr;
  if (!strcmp(pName, "vkGetDeviceProcAddr")) return (PFN_vkVoidFunction)ikdisplay_GetDeviceProcAddr;
  HOOK(CreateInstance);
  HOOK(DestroyInstance);
  HOOK(CreateDevice);
  HOOK(DestroyDevice);
  HOOK(EnumerateDeviceExtensionProperties);
  HOOK(GetPhysicalDeviceSurfaceFormatsKHR);
  HOOK(GetPhysicalDeviceSurfaceFormats2KHR);
  HOOK(CreateSwapchainKHR);
  HOOK(DestroySwapchainKHR);
  HOOK(GetSwapchainImagesKHR);
  HOOK(AcquireNextImageKHR);
  HOOK(AcquireNextImage2KHR);
  HOOK(QueuePresentKHR);
  if (!instance) return NULL;
  struct inst* in = inst_of(instance);
  return in ? in->gipa(instance, pName) : NULL;
}

EXPORT VKAPI_ATTR VkResult VKAPI_CALL
ikdisplay_NegotiateLoaderLayerInterfaceVersion(VkNegotiateLayerInterface* v) {
  if (v->loaderLayerInterfaceVersion > 2) v->loaderLayerInterfaceVersion = 2;
  v->pfnGetInstanceProcAddr = ikdisplay_GetInstanceProcAddr;
  v->pfnGetDeviceProcAddr = ikdisplay_GetDeviceProcAddr;
  v->pfnGetPhysicalDeviceProcAddr = NULL;
  return VK_SUCCESS;
}
