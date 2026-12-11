#!/bin/sh
# Behind the "iOS" app entry. Logs to /tmp/ikpanel.log.
exec >> /tmp/ikpanel.log 2>&1
echo "=== $(date '+%F %T') ikpanel"
export GLIBC_TUNABLES=glibc.rtld.optional_static_tls=4096  # libhybris EGL on 26.04
exec "$HOME/ikpanel/ikpanel" "$@"
