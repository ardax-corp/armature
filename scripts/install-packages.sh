#!/usr/bin/env bash
# Install Ubuntu packages on a CI runner: scripts/install-packages.sh PACKAGE...
# The download usually takes some seconds. Now and then a runner has a very slow
# connection to the mirror in its data center. Start again then, without it.
set -euo pipefail
mirrors=/etc/apt/apt-mirrors.txt
download() {
    # Interrupting this leaves no package half installed.
    sudo timeout "$1" apt-get update -qq &&
        sudo timeout "$1" apt-get install -y -qq --no-install-recommends --download-only "${@:2}"
}
if ! download 90 "$@"; then
    echo "::warning::The package download took too long or failed. Trying the other mirrors."
    if [[ -f $mirrors ]]; then sudo sed -i /azure/d "$mirrors"; fi
    download 300 "$@"
fi
sudo apt-get install -y --no-install-recommends "$@"
