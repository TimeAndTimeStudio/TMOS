# TMT's Bash startup settings. User shell startup files remain isolated.
alias ls='ls --color=auto'

# If the directory containing this shell is removed and later recreated, Bash
# keeps its current directory attached to the old (unlinked) inode. Re-enter
# the logical path at the next prompt once it exists again so relative paths
# and the displayed working directory follow the restored directory.
__tmt_refresh_cwd() {
  [[ -d "$PWD" ]] || return 0

  local current_identity path_identity
  current_identity=$(stat -Lc '%d:%i' -- . 2>/dev/null) || return 0
  path_identity=$(stat -Lc '%d:%i' -- "$PWD" 2>/dev/null) || return 0
  [[ "$current_identity" != "$path_identity" ]] || return 0

  local logical_cwd=$PWD previous_oldpwd=${OLDPWD-}
  builtin cd -P -- "$logical_cwd/.." && builtin cd -P -- "$logical_cwd" || return 0
  OLDPWD=$previous_oldpwd
  export OLDPWD
}

PROMPT_COMMAND=__tmt_refresh_cwd
