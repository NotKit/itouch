// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 TheKit <thekit@disroot.org>
//
// Link-time stand-in for the phone's libhybris-common.so.1, which build hosts lack: ikcamerad
// needs it as DT_NEEDED (not dlopen) so that its static TLS exists from the start.
void *android_dlopen(const char *name, int flags) { (void)name; (void)flags; return 0; }
void *android_dlsym(void *handle, const char *name) { (void)handle; (void)name; return 0; }
