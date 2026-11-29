#!/usr/bin/env bash
# Roda a cópia GOG do Shovel Knight: Treasure Trove no Linux pelo Proton Experimental da Steam.
# O prefixo Wine fica em ./prefix (os saves do jogo ficam dentro dele).
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
STEAM="$HOME/.local/share/Steam"
PROTON="$STEAM/steamapps/common/Proton - Experimental/proton"

export STEAM_COMPAT_CLIENT_INSTALL_PATH="$STEAM"
export STEAM_COMPAT_DATA_PATH="$HERE/prefix"
mkdir -p "$STEAM_COMPAT_DATA_PATH"
# GNOME/Wayland: pelo XWayland a tela cheia do jogo fica preta e "não respondendo"
# até a janela perder o foco. O driver Wayland nativo do Proton evita isso.
# SK_WAYLAND=0 volta ao XWayland.
if [ "${XDG_SESSION_TYPE:-}" = wayland ] && [ "${SK_WAYLAND:-1}" = 1 ]; then
	export PROTON_ENABLE_WAYLAND=1
fi

cd "$HERE/game"
exec "$PROTON" run "$HERE/game/ShovelKnight.exe" "$@"
