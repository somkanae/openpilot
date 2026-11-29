#!/usr/bin/bash
# Start or stop tailscaled (static binaries in /data/tailscale) according to the TailscaleDisabled param.
# Called at boot from /data/continue.sh and by the Settings > Device > Tailscale toggle.
TS=/data/tailscale
SOCK=$TS/tailscaled.sock
STATUS=$TS/status.txt

running() { pgrep -x tailscaled >/dev/null; }

# the toggle can be flipped off and on quickly: run one at a time, the stop waits for tailscaled to exit
exec 9>/tmp/ts_ctl.lock
flock 9

if [ "$(cat /data/params/d/TailscaleDisabled 2>/dev/null)" = "1" ]; then
  if running; then
    kill $(pgrep -x tailscaled)
    for _ in $(seq 1 50); do running || break; sleep 0.1; done
  fi
  echo "Off" > $STATUS
  exit 0
fi

if [ ! -x $TS/tailscaled ]; then
  echo "Not installed (/data/tailscale)" > $STATUS
  exit 0
fi

if ! running; then
  # exec so no bash is left behind holding the lock (fd 9) while tailscaled runs
  (cd $TS && exec setsid nice -n 10 ./tailscaled --tun=userspace-networking --statedir=$TS/state --socket=$SOCK) \
    </dev/null >$TS/tailscaled.log 2>&1 9>&- &
fi
echo "On, connecting..." > $STATUS
for _ in $(seq 1 20); do
  ip=$($TS/tailscale --socket=$SOCK ip -4 2>/dev/null) && [ -n "$ip" ] && { echo "On $ip" > $STATUS; exit 0; }
  sleep 1
done
