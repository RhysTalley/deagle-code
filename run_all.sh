#!/bin/sh
# Run every check and compare Deagle's verdict with the expected one.
# Usage: DEAGLE=/path/to/deagle_exe ./run_all.sh
DEAGLE=${DEAGLE:-deagle_exe}
cd "$(dirname "$0")" || exit 1
command -v "$DEAGLE" >/dev/null || { echo "Deagle not found: $DEAGLE" >&2; exit 2; }
mkdir -p logs
bad=0

check() {   # check <PASS|FAIL> <log name> <file> [options...]
    want=$1; log=logs/$2.log; shift 2
    "$DEAGLE" --64 "$@" >"$log" 2>&1
    if grep -q "VERIFICATION SUCCESSFUL" "$log"; then got=PASS
    elif grep -q "VERIFICATION FAILED" "$log"; then got=FAIL
    else got=ERROR; fi
    note=ok; [ "$got" = "$want" ] || { note=UNEXPECTED; bad=1; }
    printf '%-10s expected %s, got %-5s  %s\n' "$note" "$want" "$got" "$*"
}

check PASS capacity              cowchat_capacity.c
check FAIL capacity_control      cowchat_capacity.c     -DCHECK_REACHABILITY
check PASS conservation          cowchat_conservation.c
check FAIL conservation_original cowchat_conservation.c -DORIGINAL_CODE
check FAIL conservation_moved    cowchat_conservation.c -DCHECK_MOVE_THEN_EXIT
check FAIL conservation_refused  cowchat_conservation.c -DCHECK_REFUSED
check PASS registry              cowchat_registry.c
check FAIL registry_original     cowchat_registry.c     -DORIGINAL_CODE
check FAIL registry_control      cowchat_registry.c     -DCHECK_REACHABILITY
check FAIL registry_slot_reuse   cowchat_registry.c     -DCHECK_SLOT_REUSE
check PASS progress              cowchat_progress.c
check PASS progress_deadlock     cowchat_progress.c     --deadlock
check FAIL progress_die          cowchat_progress.c     -DDIE_UNDER_LOCK
check FAIL progress_control      cowchat_progress.c     -DCHECK_REACHABILITY
check FAIL security              cowchat_security.c
check PASS security_hardened     cowchat_security.c     -DHARDENED
exit $bad
