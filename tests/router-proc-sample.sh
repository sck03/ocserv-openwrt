#!/bin/sh
# Read-only resource sample for the acceptance runner. Never prints cmdlines.
set -eu
awk '/^cpu / { for(i=2;i<=9;i++) total+=$i; printf "cpu_total %.0f\ncpu_idle %.0f\n",total,$5+$6; exit }' /proc/stat
awk '$1=="MemAvailable:" { print "available_kib",$2; exit }' /proc/meminfo
{
    for node in /proc/[0-9]*; do
        if ! read -r comm 2>/dev/null < "$node/comm"; then continue; fi
        case "$comm" in
            ocserv*) role=server ;;
            openconnect*) role=client ;;
            *) continue ;;
        esac
        if ! read -r record 2>/dev/null < "$node/stat"; then continue; fi
        # Strip the full parenthesized comm, which may contain spaces or ')'.
        fields=${record##*) }
        set -- $fields
        [ "$#" -ge 13 ] || continue
        pss=$(awk '$1=="Pss:" { print $2; exit }' "$node/smaps_rollup" 2>/dev/null) || pss=0
        fds=0
        if [ "$role" = server ]; then
            fds=$(find "$node/fd" -mindepth 1 -maxdepth 1 2>/dev/null | wc -l)
        fi
        printf '%s %s %s %s\n' "$role" "$((${12} + ${13}))" "${pss:-0}" "$fds"
    done
} | awk '
    { ticks[$1]+=$2; pss[$1]+=$3; fds[$1]+=$4; processes[$1]++ }
    END {
        split("server client", roles)
        for(i=1;i<=2;i++) {
            r=roles[i]; printf "%s_ticks %.0f\n",r,ticks[r]; print r "_pss_kib",0+pss[r]; print r "_processes",0+processes[r]
        }
        print "server_fds",0+fds["server"]
    }'
