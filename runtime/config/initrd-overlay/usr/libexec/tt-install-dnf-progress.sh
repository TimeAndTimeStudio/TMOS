#!/bin/bash

# Parse DNF5's aggregate "Total" download bar and transaction counters. Per-RPM
# percentages restart at 0 for every package and must never be used as the
# whole install's progress.
tt_install_dnf_progress_reset() {
    TT_DNF_PROGRESS_PHASE=download
    TT_DNF_PROGRESS_PERCENT=0
    TT_DNF_PROGRESS_PHASE_CHANGED=0
    TT_DNF_PROGRESS_DOWNLOAD_MAX=0
    TT_DNF_PROGRESS_TRANSACTION_MAX=0
}

tt_install_dnf_progress_parse() {
    local line=${1-} lowercase percent index count calculated
    TT_DNF_PROGRESS_PHASE_CHANGED=0
    TT_DNF_PROGRESS_PERCENT=-1

    lowercase=${line,,}
    if [[ $TT_DNF_PROGRESS_PHASE == download && $lowercase == *'running transaction'* ]]; then
        TT_DNF_PROGRESS_PHASE=transaction
        TT_DNF_PROGRESS_PHASE_CHANGED=1
        TT_DNF_PROGRESS_PERCENT=100
        return 0
    fi

    if [[ $TT_DNF_PROGRESS_PHASE == download &&
          $line =~ \[[[:space:]]*[0-9]+/[0-9]+\][[:space:]]+Total[[:space:]]+([0-9]{1,3})% ]]; then
        percent=${BASH_REMATCH[1]}
        ((percent <= 100)) || return 1
        if ((percent > TT_DNF_PROGRESS_DOWNLOAD_MAX)); then
            TT_DNF_PROGRESS_DOWNLOAD_MAX=$percent
            TT_DNF_PROGRESS_PERCENT=$percent
            return 0
        fi
        return 1
    fi

    if [[ $TT_DNF_PROGRESS_PHASE == transaction &&
          $line =~ \[[[:space:]]*([0-9]+)/([0-9]+)\] ]]; then
        index=${BASH_REMATCH[1]}
        count=${BASH_REMATCH[2]}
        [[ $line =~ ([0-9]{1,3})% ]] || return 1
        percent=${BASH_REMATCH[1]}
        ((count > 0 && index > 0 && index <= count && percent <= 100)) || return 1
        calculated=$(( ((index - 1) * 100 + percent) / count ))
        if ((calculated > TT_DNF_PROGRESS_TRANSACTION_MAX)); then
            TT_DNF_PROGRESS_TRANSACTION_MAX=$calculated
            TT_DNF_PROGRESS_PERCENT=$calculated
            return 0
        fi
    fi
    return 1
}

tt_install_dnf_emit_progress() {
    local stage_id=$1 phase_id=$2 completed=$3
    [[ ${INSTALL_EVENT_FD:-} =~ ^[0-9]+$ && $stage_id =~ ^[a-z0-9-]+$ && \
       $phase_id =~ ^[a-z0-9-]+$ && $completed =~ ^[0-9]+$ ]] || return 0
    printf '{"kind":"progress","stage_id":"%s","phase_id":"%s","completed":%s,"total":100,"unit":"percent","source":"dnf5"}\n' \
        "$stage_id" "$phase_id" "$completed" >&"$INSTALL_EVENT_FD" 2>/dev/null || true
}

# Execute a DNF command while forwarding its output and reporting aggregate
# download/transaction progress. DNF can use CR updates, so normalize them
# before parsing. Preserve the command's exit code (the first pipeline member).
tt_install_dnf_progress_run() {
    local stage_id=$1 phase_prefix=$2 status line
    local -a pipeline_status=()
    shift 2
    [[ $stage_id =~ ^[a-z0-9-]+$ && $phase_prefix =~ ^[a-z0-9-]+$ && $# -gt 0 ]] || return 2
    tt_install_dnf_progress_reset
    set +e
    stdbuf -oL -eL "$@" 2>&1 | stdbuf -oL tr '\r' '\n' | {
        while IFS= read -r line || [[ -n $line ]]; do
            printf '%s\n' "$line"
            if tt_install_dnf_progress_parse "$line"; then
                if ((TT_DNF_PROGRESS_PHASE_CHANGED)); then
                    tt_install_dnf_emit_progress "$stage_id" "${phase_prefix}-download" 100
                    tt_install_dnf_emit_progress "$stage_id" "${phase_prefix}-transaction" 0
                elif [[ $TT_DNF_PROGRESS_PHASE == download ]]; then
                    tt_install_dnf_emit_progress "$stage_id" "${phase_prefix}-download" \
                        "$TT_DNF_PROGRESS_PERCENT"
                else
                    tt_install_dnf_emit_progress "$stage_id" "${phase_prefix}-transaction" \
                        "$TT_DNF_PROGRESS_PERCENT"
                fi
            fi
        done
    }
    pipeline_status=("${PIPESTATUS[@]}")
    set -e
    status=${pipeline_status[0]:-1}
    if ((status == 0)); then
        tt_install_dnf_emit_progress "$stage_id" "${phase_prefix}-download" 100
        tt_install_dnf_emit_progress "$stage_id" "${phase_prefix}-transaction" 100
    fi
    return "$status"
}
