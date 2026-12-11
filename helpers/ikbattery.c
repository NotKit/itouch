// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 TheKit <thekit@disroot.org>
//
// Feeds ikernel's battery link (--battery-socket) from the kernel's power_supply class, as
// iDroid's BatteryLink.java does from Android's BatteryManager: one 40-byte record ('IDBT',
// then nine i32) whenever a reading changes. ikernel waits ~2 s for the first one before
// launchd runs, so this starts first and keeps trying to connect.
//
//   ikbattery SOCKET
#include <errno.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

#define PS "/sys/class/power_supply/"

enum { STATUS_UNKNOWN = 1, STATUS_CHARGING, STATUS_DISCHARGING, STATUS_NOT_CHARGING, STATUS_FULL };
enum { PLUGGED_AC = 1, PLUGGED_USB = 2, PLUGGED_WIRELESS = 4 };

static int read_str(const char* path, char* buf, size_t len) {
  FILE* f = fopen(path, "r");
  if (!f) return -1;
  int ok = fgets(buf, (int)len, f) != NULL;
  fclose(f);
  if (!ok) return -1;
  buf[strcspn(buf, "\n")] = 0;
  return 0;
}

static long read_long(const char* path, long fallback) {
  char b[64];
  return read_str(path, b, sizeof b) ? fallback : strtol(b, NULL, 10);
}

struct report {
  uint32_t magic;
  int32_t percent, status, plugged, present, temperature, voltage, current, charge, cycles;
};

static void sample(struct report* r) {
  char s[64] = "";
  memset(r, 0, sizeof *r);
  r->magic = 0x54424449;  // 'IDBT'
  long pct = read_long(PS "battery/capacity", -1);
  r->percent = pct < 0 ? 50 : pct > 100 ? 100 : (int32_t)pct;
  read_str(PS "battery/status", s, sizeof s);
  r->status = !strcmp(s, "Charging")       ? STATUS_CHARGING
              : !strcmp(s, "Discharging")  ? STATUS_DISCHARGING
              : !strcmp(s, "Not charging") ? STATUS_NOT_CHARGING
              : !strcmp(s, "Full")         ? STATUS_FULL
                                           : STATUS_UNKNOWN;
  if (read_long(PS "usb/online", 0) > 0) r->plugged |= PLUGGED_USB;
  if (read_long(PS "ac/online", 0) > 0) r->plugged |= PLUGGED_AC;
  if (read_long(PS "wireless/online", 0) > 0) r->plugged |= PLUGGED_WIRELESS;
  // OnePlus' charger driver keeps the plug state to itself: power_supply's usb/online stays 0.
  if (read_long("/sys/class/oplus_chg/ac/online", 0) > 0) r->plugged |= PLUGGED_AC;
  if (read_long("/sys/class/oplus_chg/wireless/online", 0) > 0) r->plugged |= PLUGGED_WIRELESS;
  // Its battery says "Not charging" on a cable and off it alike.
  if (!r->plugged && (r->status == STATUS_NOT_CHARGING || r->status == STATUS_UNKNOWN))
    r->status = STATUS_DISCHARGING;
  r->present = read_long(PS "battery/present", 1) ? 1 : 0;
  long t = read_long(PS "battery/temp", 250);  // 0.1 C
  r->temperature = t < -2731 ? -2731 : t > 2000 ? 2000 : (int32_t)t;
  r->voltage = (int32_t)(read_long(PS "battery/voltage_now", 0) / 1000);  // uV, as the sysfs ABI says
  // The sign of current_now differs between drivers; the status does not.
  long ma = labs(read_long(PS "battery/current_now", 0)) / 1000;  // uA
  if (ma > 100000) ma = 100000;
  r->current = (int32_t)(r->status == STATUS_CHARGING ? ma : -ma);
  long uah = read_long(PS "battery/charge_counter", -1);
  r->charge = uah > 0 ? (int32_t)(uah / 1000) : -1;
  long cycles = read_long(PS "battery/cycle_count", -1);
  r->cycles = cycles < 0 ? -1 : (int32_t)cycles;
}

static int connect_to(const char* path) {
  struct sockaddr_un a = {.sun_family = AF_UNIX};
  if (strlen(path) >= sizeof a.sun_path) return -1;
  strcpy(a.sun_path, path);
  int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
  if (fd < 0) return -1;
  if (connect(fd, (struct sockaddr*)&a, sizeof a) == 0) return fd;
  close(fd);
  return -1;
}

static void nap_ms(long ms) {
  struct timespec t = {ms / 1000, (ms % 1000) * 1000000};
  nanosleep(&t, NULL);
}

int main(int argc, char** argv) {
  if (argc != 2) {
    fprintf(stderr, "usage: %s SOCKET\n", argv[0]);
    return 2;
  }
  for (;;) {
    int fd = connect_to(argv[1]);
    if (fd < 0) {
      nap_ms(100);
      continue;
    }
    struct report last = {0};
    for (;;) {
      struct report r;
      sample(&r);
      if (memcmp(&r, &last, sizeof r)) {
        if (send(fd, &r, sizeof r, MSG_NOSIGNAL) != (ssize_t)sizeof r) break;
        last = r;
      }
      // ikernel never writes: readable means it closed the link.
      struct pollfd p = {fd, POLLIN, 0};
      if (poll(&p, 1, 5000) > 0) break;
    }
    close(fd);
    nap_ms(500);
  }
}
