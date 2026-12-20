# ~/.profile: executed by the command interpreter for login shells.

# Set default file creation permissions (rw-r--r--)
umask 022

# Add user's private bin directories to PATH if they exist
if [ -d "$HOME/bin" ]; then
    PATH="$HOME/bin:$PATH"
fi

if [ -d "$HOME/.local/bin" ]; then
    PATH="$HOME/.local/bin:$PATH"
fi
export PATH

# Set default text editor and pager
export EDITOR="vi"
export VISUAL="$EDITOR"
export PAGER="less"

# Point interactive POSIX shells (like dash) to an rc file
export ENV="$HOME/.shinit"

# If running interactively, load ~/.shinit immediately for login shells
case $- in
    *i*)
        if [ -r "$ENV" ]; then
            . "$ENV"
        fi
        ;;
esac
