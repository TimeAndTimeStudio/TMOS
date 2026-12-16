# TMT's Bash startup settings. User shell startup files remain isolated.
export LC_ALL=C.UTF-8
export LANG=C.UTF-8
export TERM=xterm-256color
export COLORTERM=truecolor

if [ -x /usr/bin/dircolors ]; then
  test -r ~/.dircolors && eval "$(dircolors -b ~/.dircolors)" || eval "$(dircolors -b 2>/dev/null)"
fi

alias ls='ls --color=auto'
alias grep='grep --color=auto'
alias fgrep='fgrep --color=auto'
alias egrep='egrep --color=auto'
alias diff='diff --color=auto'

# Load user's .bashrc from $HOME (e.g. /var/lib/tmos/tmsystem/.bashrc) so
# PATH and environment exports added by installed apps take effect.
if [ -n "${HOME:-}" ] && [ -f "$HOME/.bashrc" ]; then
  . "$HOME/.bashrc"
fi

# Rich colored two-line prompt (Orange user, crisp white @host, muted path, orange prompt)
__HOST="$(cat /etc/hostname 2>/dev/null | tr -d '\r\n')"
[ -z "$__HOST" ] || [ "$__HOST" = "sandbox" ] && __HOST="${HOSTNAME:-tmos}"
[ "$__HOST" = "sandbox" ] && __HOST="tmos"
PS1='\n\[\e[0;38;5;208m\]┌─[TMT] \[\e[1;38;5;208m\]\u\[\e[1;37m\]@'"$__HOST"'\[\e[0;38;2;160;160;160m\] \w\[\e[0m\]\n\[\e[38;5;208m\]└─> \[\e[0m\]'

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
