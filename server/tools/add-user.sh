#!/bin/sh
# Interactive password input; all validation and updates share the LuCI backend.
set -eu
umask 077
[ "$(id -u)" = 0 ] || { printf '%s\n' 'Run this script as root.' >&2; exit 1; }
account=${1:?Usage: add-user.sh employee01 [direct|proxy]}
[ "$#" -le 2 ] || exit 1
[ -x /usr/libexec/ocserv-account ] || { printf '%s\n' 'Install the complete current server bundle first.' >&2; exit 1; }
if [ "$#" = 2 ]; then /usr/libexec/ocserv-account validate "$account" "$2"
else /usr/libexec/ocserv-account validate "$account"; fi
exec 3<>/dev/tty
terminal_state=$(stty -g <&3)
trap 'stty "$terminal_state" <&3; unset password repeated' EXIT
trap 'exit 129' HUP
trap 'exit 130' INT
trap 'exit 143' TERM
stty -echo <&3
printf 'Password: ' >&3
IFS= read -r password <&3
printf '\nRepeat password: ' >&3
IFS= read -r repeated <&3
printf '\n' >&3
stty "$terminal_state" <&3
printf '%s\n%s\n' "$password" "$repeated" | /usr/libexec/ocserv-account save "$account" "${2:-}"
