#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

if [[ "${EUID:-$(id -u)}" -eq 0 ]]; then
    echo "Внимание: скрипт предназначен для установки для текущего пользователя (без sudo)." >&2
    echo "Запустите его от обычного пользователя: ./install.sh" >&2
    exit 1
fi

if [[ ! -x "$SCRIPT_DIR/ZeroCut" || ! -x "$SCRIPT_DIR/bin/zerocut-cli" ]]; then
    echo "Ошибка: не найдены собранные бинарники ZeroCut и bin/zerocut-cli." >&2
    echo "Сначала выполните сборку (make) или запускайте скрипт из распакованного релиза." >&2
    exit 1
fi

XDG_DATA_HOME="${XDG_DATA_HOME:-$HOME/.local/share}"
INSTALL_DIR="$XDG_DATA_HOME/zerocut"
BIN_DIR="$HOME/.local/bin"
APPS_DIR="$XDG_DATA_HOME/applications"
ICON_DIR="$XDG_DATA_HOME/icons/hicolor/scalable/apps"
MIME_DIR="$XDG_DATA_HOME/mime/packages"

echo "Установка ZeroCut для пользователя $USER..."

mkdir -p "$INSTALL_DIR/bin" "$INSTALL_DIR/assets" "$BIN_DIR" "$APPS_DIR" "$ICON_DIR" "$MIME_DIR"

cp -a "$SCRIPT_DIR/ZeroCut" "$INSTALL_DIR/ZeroCut"
cp -a "$SCRIPT_DIR/bin/zerocut-cli" "$INSTALL_DIR/bin/zerocut-cli"
chmod 755 "$INSTALL_DIR/ZeroCut" "$INSTALL_DIR/bin/zerocut-cli"

if [[ -f "$SCRIPT_DIR/assets/zerocut.svg" ]]; then
    cp -a "$SCRIPT_DIR/assets/zerocut.svg" "$INSTALL_DIR/assets/zerocut.svg"
    cp -a "$SCRIPT_DIR/assets/zerocut.svg" "$ICON_DIR/zerocut.svg"
fi

if [[ -d "$SCRIPT_DIR/lib" && -n "$(ls -A "$SCRIPT_DIR/lib")" ]]; then
    rm -rf "$INSTALL_DIR/lib"
    cp -a "$SCRIPT_DIR/lib" "$INSTALL_DIR/lib"
fi

if [[ -f "$SCRIPT_DIR/uninstall.sh" ]]; then
    cp -a "$SCRIPT_DIR/uninstall.sh" "$INSTALL_DIR/uninstall.sh"
    chmod 755 "$INSTALL_DIR/uninstall.sh"
fi

ln -sf "$INSTALL_DIR/ZeroCut" "$BIN_DIR/zerocut"

cat > "$MIME_DIR/zerocut.xml" << 'EOF'
<?xml version="1.0" encoding="UTF-8"?>
<mime-info xmlns="http://www.freedesktop.org/standards/shared-mime-info">
  <mime-type type="application/x-zerocut">
    <comment>ZeroCut segment project</comment>
    <comment xml:lang="ru">Проект разметки ZeroCut</comment>
    <glob pattern="*.zcut"/>
    <icon name="zerocut"/>
  </mime-type>
</mime-info>
EOF

cat > "$APPS_DIR/zerocut.desktop" << EOF
[Desktop Entry]
Version=1.0
Type=Application
Name=ZeroCut
GenericName=Video and Audio Cutter
GenericName[ru]=Обрезка видео и аудио
Comment=Lossless video and audio cutter and merger
Comment[ru]=Обрезка и склейка видео и аудио без перекодирования
Exec="$INSTALL_DIR/ZeroCut" %f
Icon=zerocut
Terminal=false
Categories=AudioVideo;AudioVideoEditing;Video;
StartupWMClass=zerocut
MimeType=application/x-zerocut;video/x-ms-wmv;video/x-ms-asf;audio/x-ms-wma;video/mp4;video/x-matroska;video/x-msvideo;video/quicktime;video/webm;video/mpeg;video/mp2t;audio/mpeg;audio/mp4;audio/flac;audio/ogg;audio/wav;
EOF
chmod 644 "$APPS_DIR/zerocut.desktop"

if command -v update-desktop-database >/dev/null 2>&1; then
    update-desktop-database "$APPS_DIR" >/dev/null 2>&1 || true
fi
if command -v update-mime-database >/dev/null 2>&1; then
    update-mime-database "$XDG_DATA_HOME/mime" >/dev/null 2>&1 || true
fi
if command -v gtk-update-icon-cache >/dev/null 2>&1; then
    gtk-update-icon-cache -f -t "$XDG_DATA_HOME/icons/hicolor" >/dev/null 2>&1 || true
fi

echo "ZeroCut успешно установлен!"
echo "  Файлы программы: $INSTALL_DIR"
echo "  Ярлык в меню:    $APPS_DIR/zerocut.desktop"
echo "  Команда в CLI:   $BIN_DIR/zerocut"
echo "  Для удаления:    $INSTALL_DIR/uninstall.sh"
