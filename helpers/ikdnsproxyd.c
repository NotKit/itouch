// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 TheKit <thekit@disroot.org>
//
// The part of Android netd's dnsproxyd that ikernel uses (kernel/bsd_net.cpp, resolve4):
// "getaddrinfo HOST ^ FLAGS FAMILY SOCKTYPE PROTOCOL NETID" over the socket ikernel's
// --dns-socket names, answered with glibc's getaddrinfo, i.e. UT's resolver.
// Run as root on /dev/socket/dnsproxyd it drops to nobody (for a stock ikernel).
//
//   ikdnsproxyd [PATH]
#define _GNU_SOURCE
#include <arpa/inet.h>
#include <errno.h>
#include <grp.h>
#include <netdb.h>
#include <pthread.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

static int send_all(int fd, const void* p, size_t n) {
  const char* c = p;
  while (n) {
    ssize_t w = send(fd, c, n, MSG_NOSIGNAL);
    if (w < 0 && errno == EINTR) continue;
    if (w <= 0) return -1;
    c += w, n -= (size_t)w;
  }
  return 0;
}

static int send_be(int fd, uint32_t v) {
  v = htonl(v);
  return send_all(fd, &v, 4);
}

static void answer(int fd) {
  char q[512];
  size_t have = 0;
  // One NUL-terminated command per connection.
  while (have < sizeof q - 1) {
    ssize_t r = recv(fd, q + have, sizeof q - 1 - have, 0);
    if (r < 0 && errno == EINTR) continue;
    if (r <= 0) break;
    have += (size_t)r;
    if (memchr(q, 0, have)) break;
  }
  q[have] = 0;
  char host[256], service[64];
  int flags, family, socktype, protocol;
  if (sscanf(q, "getaddrinfo %255s %63s %d %d %d %d", host, service, &flags, &family, &socktype, &protocol) != 6) {
    send_all(fd, "500", 4);
    return;
  }
  struct addrinfo hints = {.ai_flags = flags, .ai_family = family, .ai_socktype = socktype, .ai_protocol = protocol};
  struct addrinfo* res = NULL;
  int err = getaddrinfo(host, strcmp(service, "^") ? service : NULL, &hints, &res);
  if (getenv("IKDNS_VERBOSE")) fprintf(stderr, "ikdnsproxyd: %s: %s\n", host, err ? gai_strerror(err) : "ok");
  if (err) {
    send_all(fd, "401", 4);
    send_be(fd, (uint32_t)err);
    return;
  }
  // netd's sendaddrinfo: per result a present flag, then flags, family, socktype, protocol,
  // address length (big-endian), the address (native), the canonical name's length (0).
  if (send_all(fd, "222", 4) == 0) {
    for (struct addrinfo* ai = res; ai; ai = ai->ai_next) {
      if (send_be(fd, 1) || send_be(fd, (uint32_t)ai->ai_flags) || send_be(fd, (uint32_t)ai->ai_family) ||
          send_be(fd, (uint32_t)ai->ai_socktype) || send_be(fd, (uint32_t)ai->ai_protocol) ||
          send_be(fd, ai->ai_addrlen) || send_all(fd, ai->ai_addr, ai->ai_addrlen) || send_be(fd, 0))
        break;
    }
    send_be(fd, 0);
  }
  freeaddrinfo(res);
}

static void* serve(void* arg) {
  int fd = (int)(intptr_t)arg;
  answer(fd);
  close(fd);
  return NULL;
}

int main(int argc, char** argv) {
  const char* path = argc > 1 ? argv[1] : "/dev/socket/dnsproxyd";
  signal(SIGPIPE, SIG_IGN);
  struct sockaddr_un a = {.sun_family = AF_UNIX};
  if (strlen(path) >= sizeof a.sun_path) return 2;
  strcpy(a.sun_path, path);
  int ls = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
  unlink(path);
  if (ls < 0 || bind(ls, (struct sockaddr*)&a, sizeof a) || chmod(path, 0666) || listen(ls, 64)) {
    perror("ikdnsproxyd: listen");
    return 1;
  }
  if (getuid() == 0) {
    if (setgroups(0, NULL) || setgid(65534) || setuid(65534)) {
      perror("ikdnsproxyd: drop privileges");
      return 1;
    }
  }
  fprintf(stderr, "ikdnsproxyd: on %s\n", path);
  for (;;) {
    int fd = accept4(ls, NULL, NULL, SOCK_CLOEXEC);
    if (fd < 0) {
      if (errno == EINTR) continue;
      perror("ikdnsproxyd: accept");
      return 1;
    }
    struct timeval tv = {10, 0};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    pthread_t t;
    pthread_attr_t at;
    pthread_attr_init(&at);
    pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
    if (pthread_create(&t, &at, serve, (void*)(intptr_t)fd)) close(fd);
    pthread_attr_destroy(&at);
  }
}
