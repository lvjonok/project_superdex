#!/usr/bin/env bash
# Runs a SuperDex level headless on this Linux machine and streams it to a browser with Pixel
# Streaming 2; the browser's keyboard and mouse drive the game.
#
# Usage: ./pixel_stream.sh [--turn] [map] [UnrealEditor arguments...]
#   map     default /SuperDexExamples/Sampler/L_Sampler
#   --turn  also run a TURN server on 127.0.0.1:3478 (TCP), for a viewer that reaches this machine
#           only through `ssh -L 8880:localhost:8880 -L 3478:localhost:3478 <this host>`. It opens
#           http://localhost:8880/?ForceTURN=true
# A viewer on the LAN or Tailscale opens http://<this host>:8880 directly. Without -ExecCmds, the
# camera is moved to frame the table. UE_ROOT defaults to ~/UnrealEngine/5.5. The first run fetches
# and builds Epic's signalling web server into the engine's PixelStreaming2 plugin.
set -euo pipefail

UE_ROOT="${UE_ROOT:-$HOME/UnrealEngine/5.5}"
PROJECT="$(cd -- "$(dirname -- "$0")" && pwd)/SuperDexUnreal.uproject"
WEB="$UE_ROOT/Engine/Plugins/Media/PixelStreaming2/Resources/WebServers"
SIGNALLING="$WEB/SignallingWebServer"
NODE="$SIGNALLING/platform_scripts/bash/node/bin/node"

TURN=0
if [[ "${1:-}" == "--turn" ]]; then
  TURN=1
  shift
fi
MAP="${1:-/SuperDexExamples/Sampler/L_Sampler}"
shift || true
case " $* " in
  *" -ExecCmds="*) ;;
  *) set -- "$@" "-ExecCmds=BugItGo -110 0 140 -25 0 0" ;;
esac

if [[ ! -d "$SIGNALLING/dist" ]]; then
  bash "$WEB/get_ps_servers.sh"
  (
    SCRIPT_DIR="$SIGNALLING/platform_scripts/bash"
    cd "$SCRIPT_DIR"
    . ./common.sh
    setup_node && setup_libraries && setup_frontend && build_wilbur
  )
fi

PIDS=()
trap 'kill "${PIDS[@]}" 2>/dev/null || true' EXIT

PEER_OPTIONS=()
if ((TURN)); then
  nix shell nixpkgs#coturn -c turnserver -n --listening-ip=127.0.0.1 --relay-ip=127.0.0.1 \
    --allow-loopback-peers --lt-cred-mech --user superdex:superdex --realm superdex -p 3478 \
    --log-file stdout >/dev/null &
  PIDS+=($!)
  PEER_OPTIONS=(--peer_options
    '{"iceServers":[{"urls":["turn:127.0.0.1:3478?transport=tcp"],"username":"superdex","credential":"superdex"}]}')
fi

(cd "$SIGNALLING" && exec "$NODE" dist/index.js --no_config --serve --http_root www \
  --homepage player.html --player_port 8880 --streamer_port 8888 "${PEER_OPTIONS[@]}") &
PIDS+=($!)

echo "Pixel Streaming: open one of"
for IP in $(hostname -I); do
  [[ "$IP" == *:* ]] || echo "  http://$IP:8880"
done
if ((TURN)); then
  echo "  http://localhost:8880/?ForceTURN=true  (through the ssh tunnel)"
fi

# libwebsockets fails to start under the default huge descriptor limit.
ulimit -n 65536
"$UE_ROOT/Engine/Binaries/Linux/UnrealEditor-Cmd" "$PROJECT" "$MAP" -game -RenderOffscreen \
  -nosound -unattended -stdout -ResX=1280 -ResY=720 \
  -PixelStreamingSignallingURL=ws://127.0.0.1:8888 "$@"
