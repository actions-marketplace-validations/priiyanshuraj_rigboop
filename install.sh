#!/bin/sh
# Rigboop 0.6.0 standalone release installer. No sudo or shell startup edits.
set -eu
install_rigboop() (
    if [ "$(uname -s)/$(uname -m)" != Linux/x86_64 ]; then
        echo "Rigboop 0.6.0 binaries support Linux x86-64 only." >&2
        exit 2
    fi
    version=0.6.0
    digest=61ad2fb2cde0054901ebd193389015794edb72d2fe98f7ef068661f1419b9c08
    archive=rigboop-linux-x86_64.tar.gz
    dest=${RIGBOOP_BIN_DIR:-"$HOME/.local/bin"}
    mkdir -p "$dest"
    work=$(mktemp -d "$dest/.rigboop.XXXXXXXX")
    trap 'rm -rf "$work"' EXIT
    if [ -n "${RIGBOOP_ARCHIVE:-}" ]; then
        cp "$RIGBOOP_ARCHIVE" "$work/$archive"
    else
        curl --proto '=https' --proto-redir '=https' -fsSL --retry 3 \
            "https://github.com/priiyanshuraj/rigboop/releases/download/v$version/$archive" \
            -o "$work/$archive"
    fi
    (cd "$work" && printf '%s  %s\n' "$digest" "$archive" | sha256sum --check --status -) || {
        echo "Rigboop checksum mismatch. Installation stopped." >&2
        exit 1
    }
    tar -xzf "$work/$archive" -C "$work" rigboop
    chmod 755 "$work/rigboop"
    [ "$("$work/rigboop" --version)" = "$version" ]
    mv -fT "$work/rigboop" "$dest/rigboop"
    printf 'Installed Rigboop %s at %s/rigboop\n' "$version" "$dest"
    case ":$PATH:" in
        *":$dest:"*) echo "Try: rigboop demo" ;;
        *) printf 'Try: "%s/rigboop" demo\nAdd %s to PATH for the short command.\n' "$dest" "$dest" ;;
    esac
)
install_rigboop
