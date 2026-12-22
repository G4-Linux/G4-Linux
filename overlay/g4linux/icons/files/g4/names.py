# SPDX-License-Identifier: GPL-2.0-or-later
"""Which icon names are anybody's, and which are one program's or company's. WhiteSur draws hundreds of programs' icons after their own;
G4 Linux ships none of those: a program shows the icon it brings. install.py takes the others away, marks.py refuses them."""
import re
_WORDS = """help web-browser internet-web-browser webbrowser-app web-browser-app text-editor calendar calc calculator contacts addressbook clock login lock-screen log-out logout shutdown reboot
 suspend hibernate switch-user session-properties user-info userinfo users extensions fonts bluetooth bluetooth-inactive printer scanner input-mouse input-tablet input-keyboard drive-removable-media
 file-manager user-file-manager mail-client email terminal terminal_su x-terminal-emulator utilities_terminal keyring-manager dialog-password firewall logview menu-editor theme-config online-account remote-desktop
 accessibility accessibility-directory accessibility_section access dictionary documentation audio-player audio-recorder image-viewer video-player music photos maps software icon-preview desktop dock info update
 speedometer addon separator spacer pointing hearing seeing processes task-list icon-task-list password-manager power-statistics power-saving workspace-switcher device-notifier download hotspot open-menu
 window-duplicate tools-check-spelling financial-schedule deskbar-applet indicator-applet application-default-icon application-rss application-pdf application-x-executable""".split()
_GENERAL = re.compile(r"""(accessories|applications|preferences|system|utilities|multimedia|network|internet|media|x-office|office|software|softwarecenter|help|web-browser|view|document|user|prefs|desktop-effects?|workspace-switcher)([-_].*)?$
 |(address-book|backups|calendar|camera|clock|disk-usage|disk-utility|documents|docviewer|ebook-reader|error|filemanager|gallery|games|log-viewer|mail|maps|mediaplayer|messaging|music|notes|packages|podcasts|screenshot|sudoku|to-do|usage|weather)-app$
 |g4-""", re.X)
# General to look at, but a company's or a project's all the same.
_NOT = re.compile(r"ubuntu|debian|mint\b|deepin|yast|kde|plasma|baloo|gtk-config|preferences-git$|vmware|chemtool|clementine|vrmonitor|internet-archive|system-config-|userdrake|x-firmware|wps-office|telegram|spotify|banshee|applications-python|virtualization-vm|tweaks-cerbere")
_COLOUR_NOT = ("internet-chat",)     # (its glyph is a plain bubble, its picture a messenger's)
def general(name):
    n = re.sub(r"(-symbolic|-rtl|-ltr)+$", "", name)
    if name in _COLOUR_NOT: return False
    return (n in _WORDS or bool(_GENERAL.match(n))) and not _NOT.search(n)
# Company and program marks among the glyphs of the other folders (toolbars, status, small folders).
MARKS = re.compile(r"""im-(aim|facebook|gadugadu|google|google-talk|icq|identi\.ca|jabber|msn|qq|skype|twitter|yahoo|youtube)$ | (dropboxstatus|dropbox|slack|telegram|steam|steam_tray|nvidia|bumblebee|optimus|prime-indicator|twitter|acrobat|obs|motrix
 |qbittorrent|transmission|riot|teamviewer|skype|spotify|uget|ulauncher|liferea|manjaro|mintupdate|arch|safeeyes|haguichi|solaar|quassel|kpackagekit|dino|haeckerfelix|org\.gnome|org\.kde|org\.xfce|org\.remmina|budgie|cinnamon|nemo|blueman)([-_.].*)?$
 |folder-(android|apple|blender|deb|docker|dropbox|flatpak|gdrive|git|github|gitlab|gnome|godot|google-drive|java|mega|meocloud|owncloud|nextcloud|onedrive|pcloud|snap|steam|vbox|windows|wine|yandex-disk|appimage|rpm|copy-cloud)$""", re.X)
def mark(name): return bool(MARKS.match(re.sub(r"(-symbolic|-rtl|-ltr)+$", "", name)))
