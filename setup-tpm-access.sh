#!/bin/bash
# Grant the current desktop user access to the TPM WITHOUT adding them to a
# group. It installs a udev rule tagged "uaccess", so systemd-logind gives the
# active session user an ACL on the TPM devices. This is the automated process
# an installer would run once (it needs root, via sudo below).
#
#   ./setup-tpm-access.sh            install the rule
#   ./setup-tpm-access.sh --remove   remove it again
set -e

RULE=/etc/udev/rules.d/60-tpm-keysigndemo.rules

if [ "$1" == "--remove" ]; then
    echo "Removing $RULE ..."
    sudo rm -f "$RULE"
    sudo udevadm control --reload-rules
    sudo udevadm trigger /dev/tpmrm0 2>/dev/null || sudo udevadm trigger
    echo "Removed."
    exit 0
fi

if [ ! -e /dev/tpmrm0 ] && [ ! -e /dev/tpm0 ]; then
    echo "No TPM device found (/dev/tpm0, /dev/tpmrm0). Is a TPM enabled in BIOS?" >&2
    exit 1
fi

echo "Installing $RULE (uaccess for the active session user)..."
sudo tee "$RULE" >/dev/null <<'RULES'
# Give the logged-in user access to the TPM via logind ACLs (no group needed).
KERNEL=="tpm0",   TAG+="uaccess"
KERNEL=="tpmrm0", TAG+="uaccess"
RULES

echo "Reloading udev and re-triggering the TPM devices..."
sudo udevadm control --reload-rules
sudo udevadm trigger /dev/tpmrm0 2>/dev/null || sudo udevadm trigger

echo
echo "Current permissions:"
getfacl /dev/tpmrm0 2>/dev/null | sed 's/^/    /' || ls -l /dev/tpmrm0

echo
echo "Done. The ACL applies to your ACTIVE graphical session."
echo "If access is still denied, log out and back in once (or reboot), then run ./build.sh."
