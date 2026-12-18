#!/usr/bin/env bash
set -euo pipefail

if [[ "${EUID:-$(id -u)}" -eq 0 ]]; then
    echo "Внимание: скрипт предназначен для удаления пользовательской установки (без sudo)." >&2
    echo "Запустите его от обычного пользователя: ./uninstall.sh" >&2
    exit 1
fi

XDG_DATA_HOME="${XDG_DATA_HOME:-$HOME/.local/share}"
INSTALL_DIR="$XDG_DATA_HOME/zerocut"
BIN_LINK="$HOME/.local/bin/zerocut"
DESKTOP_FILE="$XDG_DATA_HOME/applications/zerocut.desktop"
ICON_FILE="$XDG_DATA_HOME/icons/hicolor/scalable/apps/zerocut.svg"
MIME_FILE="$XDG_DATA_HOME/mime/packages/zerocut.xml"

echo "Удаление ZeroCut для пользователя $USER..."

rm -f "$BIN_LINK" "$DESKTOP_FILE" "$ICON_FILE" "$MIME_FILE"
rm -rf "$INSTALL_DIR"

if command -v update-desktop-database >/dev/null 2>&1; then
    update-desktop-database "$XDG_DATA_HOME/applications" >/dev/null 2>&1 || true
fi
if command -v update-mime-database >/dev/null 2>&1; then
    update-mime-database "$XDG_DATA_HOME/mime" >/dev/null 2>&1 || true
fi
if command -v gtk-update-icon-cache >/dev/null 2>&1; then
    gtk-update-icon-cache -f -t "$XDG_DATA_HOME/icons/hicolor" >/dev/null 2>&1 || true
fi

echo "ZeroCut полностью удалён."
